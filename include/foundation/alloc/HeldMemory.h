#pragma once

// The held memory of the allocator: the bytes that the purge can give back to the kernel, and the start
// of the memory helper of the process.
//
//   HeldMemory              the count of the held bytes and the start of the helper
//   process_held_memory     the one of the process
//   note_mapped(bytes)      a take mapped memory, or it took purged memory.  Past the limit, the call
//                           runs the start
//   look_at_limit()         past the limit, the call runs the start.  A take of a free chunk makes it, and
//                           the first take of a span or of a large block in a child of a fork
//   has_start_for_map(bytes)  true when a map of so many bytes runs the start of the large maps
//   look_at_large_map()     a take maps kLargeMapBytes or more, or a large block has so many bytes with no
//                           frame.  The call runs the start of the large maps
//   note_returned(bytes)    memory went back to the kernel
//   held()                 the held bytes
//   is_past_limit()         true when the held bytes are past an armed limit
//   arm(turn, limit, start)
//   arm_large_maps(turn, start)
//   silence(turn)           the changes of the start
//   waits_for_large_map()   true while the start of the large maps is armed
//   waits_for_limit()       true while the start of the limit is armed
//   MemoryHelperTurnProof   the proof of the thread that has the turn of the helper
//
// Held memory
//   The count holds the chunks, the large blocks and the spans of a class, because the purge can give their
//   pages back.  A span past the largest class goes to the kernel at its end, so it does not count.  The
//   count is an estimate: a fresh chunk counts whole, before the first write to it, and a return of
//   some free pages of a chunk does not count.
//   Only the thread that owns a chunk, a span or a large block at that time counts its bytes, and a step of the
//   purge owns the granules of its call.  So each return comes after its take, and the count is never less
//   than zero.
//   A take of free memory that no purge touched does not count again, and a release does not count.
//   But a child of a fork can start past the limit with free memory of its parent, and it can live from that
//   memory and map none.  So its first take of a span looks at the limit (the repair after a fork of
//   foundation/alloc/Root.h), its first take of a large block does (the fork of
//   foundation/alloc/LargeBlocks.h), and so does each take of a free chunk.  A take of a free span or of a free
//   large block in each other process needs no look, because the count rises only with a take that maps, and
//   that take looks.
//
// Start
//   The memory helper is a thread that gives free memory back (fixy/os/MemoryHelper.h).  This layer
//   starts no thread, so the upper layer gives a function to arm.  The limit is kNever while no take is to
//   start the helper: before the first arm, while the helper runs, and with the helper off.  A program that
//   links only foundation has no arm, so its limit stays there.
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
// Large maps
//   A helper that nobody asked for may cost no take more than the spread of its time.  The start of a thread
//   takes 0.2 to 0.3 ms in a program that wrote 256 MiB, because these writes leave nothing of the kernel in the
//   caches.  A take of 4 MiB needs 3.1 ms with the faults of its pages, and nine of ten need less than 3.4 ms.  So
//   only a take that maps kLargeMapBytes runs such a start.  It needs 25 ms, with a spread of 1.8 ms.
//   One word holds the fewest bytes of a map that runs the start.  While no start is armed, it holds more bytes than
//   each map.  So a take that maps makes one compare with that word, and a take that maps nothing reads nothing.
//
// Room
//   One word holds the room: the limit less the held bytes.  A take makes one subtraction, and a room less than
//   zero is past the limit.  So a take reads no second word.
//   Each take, each return and each limit is a count of whole units of 4 KiB.  So the low 12 bits of the word
//   are free, and they hold the number of the last change of the limit.  Two words hold a limit, one for the
//   even numbers and one for the odd ones.  A change writes the limit of the next number, and then one addition
//   moves the room and the number together.  So a child of a fork has a right count, also when the fork came in
//   the middle of a change.
//   held() reads the number, the limit of that number, and the number again.  The limit of a number changes only
//   after the number did, so two equal numbers tell of one limit.  Else the read comes again.
//
// Order of a take and a look
//   A take and a look (is_past_limit) both change the room, and the look adds zero.  So one of the two comes
//   first.  When it is the take, the look reads its bytes.  When it is the look, the take sees each write
//   before the look, such as a free turn.
//
// Turn
//   One thread at a time has the turn of the helper, and only that thread changes the start.  The type
//   holds this rule: each change of the start takes the proof, and only the class of the turn in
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

// The function that a take past the limit runs, or one that maps much memory.
using HelperStart = void (*)() noexcept;

// The fewest bytes of a fresh span whose take runs the start of the large maps.
inline constexpr ::foundation::core::ByteCount kLargeMapBytes{std::size_t{32} << 20};

// Each thread that maps memory writes the count, so the object has a cache line of its own.
class alignas(64) HeldMemory final {
public:
    constexpr HeldMemory() noexcept = default;
    HeldMemory(HeldMemory const&) = delete("each take of the process counts in the one object");
    HeldMemory& operator=(HeldMemory const&) = delete("each take of the process counts in the one object");

    void note_mapped(::foundation::core::ByteCount bytes) noexcept {
        std::int64_t const taken = units_of_(bytes);
        // The form makes one subtraction whose sign the branch reads.
        if (room_.fetch_sub_acq_rel(taken) - taken < 0) [[unlikely]]
            run_start_();
    }

    // Looks at the limit in a take of memory that counts already.  Complexity: one load.
    void look_at_limit() noexcept {
        if (room_.load_acquire() < 0) [[unlikely]]
            run_start_();
    }

    // True for a map of kLargeMapBytes or more while the start of the large maps is armed.  Complexity: one load.
    [[nodiscard]] bool has_start_for_map(::foundation::core::ByteCount bytes) const noexcept {
        return bytes.raw() >= large_bytes_.load_acquire();
    }
    // Runs the start of the large maps, if there is one.  Complexity: one load.
    [[gnu::cold, gnu::noinline]] void look_at_large_map() noexcept { run_(large_start_); }

    void note_returned(::foundation::core::ByteCount bytes) noexcept {
        static_cast<void>(room_.fetch_add_acq_rel(units_of_(bytes)));
    }

    // Reads again after a change of the limit, so the loop ends when the thread with the turn makes no change.
    [[nodiscard]] ::foundation::core::ByteCount held() const noexcept {
        for (;;) {
            std::int64_t const room = room_.load_acquire();
            std::int64_t const change = change_of_(room);
            std::int64_t const limit = limit_of_(change);
            if (change_of_(room_.load_acquire()) != change) continue;
            return ::foundation::core::ByteCount{
                ::foundation::core::saturating_narrow<std::size_t>(limit - (room - change))};
        }
    }

    // True when the held bytes are past an armed limit.  The read is a change by zero, so it has a place in the
    // order of the takes (the order of a take and a look).
    [[nodiscard]] bool is_past_limit() noexcept { return room_.fetch_add_acq_rel(0) < 0; }

    [[nodiscard]] bool waits_for_large_map() const noexcept { return large_bytes_.load_acquire() != kNoMap; }
    [[nodiscard]] bool waits_for_limit() const noexcept { return start_.load_acquire() != nullptr; }

    // Lets each take past the limit run start.  The limit counts in whole units of 4 KiB.
    void arm(MemoryHelperTurnProof const& /*turn*/, ::foundation::core::ByteCount limit, HelperStart start) noexcept {
        silence_large_maps_();
        start_.store_release(start);
        std::int64_t const wanted = signed_of_(limit);
        move_limit_(wanted - change_of_(wanted));
    }

    // Lets only the takes that map kLargeMapBytes or more run start.
    void arm_large_maps(MemoryHelperTurnProof const& turn, HelperStart start) noexcept {
        silence(turn);
        large_start_.store_release(start);
        large_bytes_.store_release(kLargeMapBytes.raw());
    }

    // Lets no take run a start.
    void silence(MemoryHelperTurnProof const& /*turn*/) noexcept {
        move_limit_(kNever);
        start_.store_release(nullptr);
        silence_large_maps_();
    }

private:
    // Past each count of bytes, and far enough from the end of the type for each sum of the two.
    static constexpr std::int64_t kNever = std::int64_t{1} << 61;
    // More bytes than each map, so no take runs the start of the large maps.
    static constexpr std::size_t kNoMap = ~std::size_t{0};
    // The bits of the room that hold the number of the last change of the limit (the room).
    static constexpr std::int64_t kChangeBits = 4095;

    // No block has 2^63 bytes, so the bits are the same number.
    [[nodiscard]] static constexpr std::int64_t signed_of_(::foundation::core::ByteCount bytes) noexcept {
        return ::foundation::core::wrapping_narrow<std::int64_t>(bytes.raw());
    }

    // The bytes of a take or of a return.  A count with a part of a unit would change the number of the limit.
    [[nodiscard]] static constexpr std::int64_t units_of_(::foundation::core::ByteCount bytes) noexcept {
        CRUCIBLE_FATAL_INVARIANT(change_of_(signed_of_(bytes)) == 0);
        return signed_of_(bytes);
    }

    [[nodiscard]] static constexpr std::int64_t change_of_(std::int64_t room) noexcept { return room & kChangeBits; }

    // The limit of a change, as one of the two words.
    [[nodiscard]] std::int64_t limit_of_(std::int64_t change) const noexcept {
        return change % 2 == 0 ? even_limit_.load_acquire() : odd_limit_.load_acquire();
    }

    // Only the thread with the turn changes the number, so the number stays the same between the two reads.
    void move_limit_(std::int64_t limit) noexcept {
        std::int64_t const change = change_of_(room_.load_acquire());
        std::int64_t const next = change_of_(change + 1);
        std::int64_t const before = limit_of_(change);
        (next % 2 == 0 ? even_limit_ : odd_limit_).store_release(limit);
        static_cast<void>(room_.fetch_add_acq_rel((limit + next) - (before + change)));
    }

    // The bytes go first here and last in arm_large_maps.  So a child of a fork between the two writes of a change finds
    // either an armed start with its function, or none that is armed.
    void silence_large_maps_() noexcept {
        large_bytes_.store_release(kNoMap);
        large_start_.store_release(nullptr);
    }

    // A silence after the look of the take leaves no function.
    static void run_(::foundation::core::Atomic<HelperStart> const& word) noexcept {
        HelperStart const start = word.load_acquire();
        if (start != nullptr) start();
    }
    [[gnu::cold, gnu::noinline]] void run_start_() noexcept { run_(start_); }

    ::foundation::core::Atomic<std::int64_t> room_{kNever};
    ::foundation::core::Atomic<std::int64_t> even_limit_{kNever};
    ::foundation::core::Atomic<std::int64_t> odd_limit_{kNever};
    ::foundation::core::Atomic<HelperStart> start_{nullptr};
    ::foundation::core::Atomic<HelperStart> large_start_{nullptr};
    // The fewest bytes of a map that runs large_start_, or kNoMap.
    ::foundation::core::Atomic<std::size_t> large_bytes_{kNoMap};
};

// The held memory of the process.
CRUCIBLE_PROCESS_WIDE inline constinit HeldMemory process_held_memory{};

}  // namespace foundation::alloc
