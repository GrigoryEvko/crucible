#pragma once

// The held memory of the allocator: the bytes that the purge can give back to the kernel.
//
//   HeldMemory            the count of the held bytes
//   process_held_memory   the one of the process
//   note_mapped(bytes)    a take mapped memory, or it took purged memory
//   note_returned(bytes)  memory went back to the kernel
//   held()                the held bytes
//
// Held memory
//   The count holds the chunks and the spans of a class, because the purge can give their pages
//   back.  A span past the largest class goes to the kernel at its end, so it does not count.  The
//   count is an estimate: a fresh chunk counts whole, before the first write to it, and a return of
//   some free pages of a chunk does not count.
//   Only the thread that owns a chunk or a span at that time counts its bytes.  So each return comes
//   after its take, and the count is never less than zero.
//   A take of free memory that no purge touched does not count again, and a release does not count.

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

namespace foundation::alloc {

// Each thread that maps memory writes the count, so the object has a cache line of its own.
class alignas(64) HeldMemory final {
public:
    constexpr HeldMemory() noexcept = default;
    HeldMemory(HeldMemory const&) = delete("each take of the process counts in the one object");
    HeldMemory& operator=(HeldMemory const&) = delete("each take of the process counts in the one object");

    void note_mapped(::foundation::core::ByteCount bytes) noexcept {
        static_cast<void>(held_.fetch_add_acq_rel(bytes.raw()));
    }

    void note_returned(::foundation::core::ByteCount bytes) noexcept {
        static_cast<void>(held_.fetch_sub_acq_rel(bytes.raw()));
    }

    [[nodiscard]] ::foundation::core::ByteCount held() const noexcept {
        return ::foundation::core::ByteCount{held_.load_acquire()};
    }

private:
    ::foundation::core::Atomic<std::size_t> held_{0};
};

// The held memory of the process.
CRUCIBLE_PROCESS_WIDE inline constinit HeldMemory process_held_memory{};

}  // namespace foundation::alloc
