#pragma once

// The held memory of the allocator: the bytes that the purge can give back to the kernel, and the start
// of the memory helper of the process.
//
//   HeldMemory              the count of the held bytes and the start of the helper
//   process_held_memory     the one of the process
//   note_mapped(bytes)      a take mapped memory, or it took purged memory.  Past the limit, the call
//                           runs the start
//   note_returned(bytes)    memory went back to the kernel
//   held()                  the held bytes
//   is_past_limit()         true when the held bytes are past an armed limit
//   arm(turn, limit, start)
//   silence(turn)           the two changes of the start
//   MemoryHelperTurnProof   the proof of the thread that has the turn of the helper
//
// Held memory
//   The count holds the chunks and the spans of a class, because the purge can give their pages
//   back.  A span past the largest class goes to the kernel at its end, so it does not count.  The
//   count is an estimate: a fresh chunk counts whole, before the first write to it, and a return of
//   some free pages of a chunk does not count.
//   Only the thread that owns a chunk or a span at that time counts its bytes.  So each return comes
//   after its take, and the count is never less than zero.
//   A take of free memory that no purge touched does not count again, and a release does not count.
//
// Start
//   The memory helper is a thread that gives free memory back (fixy/os/MemoryHelper.h).  This layer
//   starts no thread, so the upper layer gives a function to arm.  room_ holds the bytes that the takes
//   can still map before the start: the limit less the held bytes.  So a take pays one subtraction and one
//   branch on its path to the kernel.  The limit is kNever while no take is to start the helper: before the
//   first arm, while the helper runs, and with the helper off.
//   start_ holds the function, or none while the start is silent.  So no word tells of an armed start that
//   has no function.  Each take past the limit runs the function, until a thread with the turn changes the
//   limit.
//   A take calls note_mapped before its heap changes: for a chunk and for a purged span when it is
//   whole, and for a fresh span before the map.  So a start in a take of a fresh span takes the
//   address space of its thread before the span takes its own.
//   The function takes no block of the allocator, and it waits for no other thread.  This is a rule
//   of each take: a take never waits with no bound for a thread that gives memory back.  It has two
//   exceptions, whose time only the CPU of that thread bounds.  Both concern the pages of the own heap of
//   the take alone:
//     - A take of a page that lies in a call of the purger (the wait of foundation/alloc/RunBox.h)
//     - The first slow path of a thread that slept, while the purger walks one chunk of its heap (the
//       visits of foundation/alloc/HeapState.h)
//
// Turn
//   One thread at a time has the turn of the helper, and only that thread changes the start.  The type
//   holds this rule: arm and silence take the proof, and only the class of the turn in
//   src/fixy/os/MemoryHelper.cpp makes one.

#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The turn of the memory helper.  src/fixy/os/MemoryHelper.cpp has its one definition.
class MemoryHelperTurn;

// The role of the thread with the turn: it is the one writer of the start of the helper.
struct MemoryHelperStart final {};

using MemoryHelperTurnProof = ::foundation::SoleWriterProof<MemoryHelperTurn, MemoryHelperStart>;

// The function that a take past the limit runs.
using HelperStart = void (*)() noexcept;

// Each thread that maps memory writes the count, so the object has a cache line of its own.
class alignas(64) HeldMemory final {
public:
    constexpr HeldMemory() noexcept = default;
    HeldMemory(HeldMemory const&) = delete("each take of the process counts in the one object");
    HeldMemory& operator=(HeldMemory const&) = delete("each take of the process counts in the one object");

    void note_mapped(::foundation::core::ByteCount bytes) noexcept {
        std::int64_t const taken = signed_of_(bytes);
        // The form makes one subtraction whose sign the branch reads.
        if (room_.fetch_sub_acq_rel(taken) - taken < 0) [[unlikely]]
            run_start_();
    }

    void note_returned(::foundation::core::ByteCount bytes) noexcept {
        static_cast<void>(room_.fetch_add_acq_rel(signed_of_(bytes)));
    }

    // The two loads can meet a change of the limit, and the answer is then wrong for that time.  The
    // limit does not change while the helper runs, and it does not change beside a thread with the turn.
    [[nodiscard]] ::foundation::core::ByteCount held() const noexcept {
        std::int64_t const held = limit_.load_acquire() - room_.load_acquire();
        return ::foundation::core::ByteCount{::foundation::core::saturating_narrow<std::size_t>(held)};
    }

    // True when the held bytes are past an armed limit.  The read is a change by zero, so it has a place in
    // the order of the takes.  A take that comes after it in that order sees each write before the read.
    [[nodiscard]] bool is_past_limit() noexcept { return room_.fetch_add_acq_rel(0) < 0; }

    // Lets each take past the limit run start.
    void arm(MemoryHelperTurnProof const& /*turn*/, ::foundation::core::ByteCount limit, HelperStart start) noexcept {
        start_.store_release(start);
        move_limit_(signed_of_(limit));
    }

    // Lets no take run the start.
    void silence(MemoryHelperTurnProof const& /*turn*/) noexcept {
        move_limit_(kNever);
        start_.store_release(nullptr);
    }

private:
    // Past each count of bytes, and far enough from the end of the type for each sum of the two.
    static constexpr std::int64_t kNever = std::int64_t{1} << 61;

    // No block has 2^63 bytes, so the bits are the same number.
    [[nodiscard]] static constexpr std::int64_t signed_of_(::foundation::core::ByteCount bytes) noexcept {
        return ::foundation::core::wrapping_narrow<std::int64_t>(bytes.raw());
    }

    // The room changes by the difference of the limits, so the takes beside the change stay in the count.
    void move_limit_(std::int64_t limit) noexcept {
        std::int64_t const before = limit_.exchange_acq_rel(limit);
        static_cast<void>(room_.fetch_add_acq_rel(limit - before));
    }

    [[gnu::cold, gnu::noinline]] void run_start_() noexcept {
        // A silence after the subtraction of the take leaves no function.
        HelperStart const start = start_.load_acquire();
        if (start != nullptr) start();
    }

    ::foundation::core::Atomic<std::int64_t> room_{kNever};
    ::foundation::core::Atomic<std::int64_t> limit_{kNever};
    ::foundation::core::Atomic<HelperStart> start_{nullptr};
};

// The held memory of the process.
CRUCIBLE_PROCESS_WIDE inline constinit HeldMemory process_held_memory{};

}  // namespace foundation::alloc
