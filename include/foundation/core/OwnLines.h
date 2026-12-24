#pragma once

// The take of cache lines by the last reader of memory that goes round.
//
//   own_lines(view)     makes the core of the caller the one holder of each line of the
//                       view.  It changes no value
//
// Use
//   Memory goes round between a writer and a reader on two cores.  After the read, the
//   caches of both hold a copy of each line.  The next write of the writer finds its own
//   copy, and it must first end the one of the reader.  So its stores leave the store queue
//   slowly, and a program that goes on with stores of its own waits for them.
//
//   A reader that stores one byte of each line back after its last read ends the copy of
//   the writer.  The next write then finds no copy at home, so it asks for the line as for
//   any other one, and the hardware asks for the later lines ahead.  A prefetch for a write
//   does not have this effect on the processor below, on neither side.
//
// Right
//   The caller is the one holder of the memory: each other reader ended its reads, and the
//   writer gets the memory back only after the call.  So a door that gives memory back
//   calls it, and a reader with a view of const elements cannot.  The elements are
//   trivially copyable, so no atomic cell is one of them: a second thread can write such a
//   cell at the same time, and the store back would end that write.  The stores stay inside
//   the view, so memory of a second holder on the first or the last line is safe.
//
// Cost
//   AMD EPYC 9754, cores of two cache groups, a buffer of 704 KiB, 11 lines for each step
//   of the writer and 100 steps of its own work after them.  The writer takes 1,328 cycles,
//   and 472 when the reader stores back.  With both cores in one group it takes 540 and 472.
//   The reader pays 1 to 4 cycles more for a line.  A flush of the lines has the same effect
//   for the writer, and it costs the reader 6 to 8 cycles for a line and sends each line to
//   the memory.  Memory that is larger than the caches gains less, because its lines leave
//   them before the next write.  Memory that is smaller than the first cache gains nothing.
//
// Orders
//   The stores order nothing.  The release store or the read-modify-write that gives the
//   memory back comes after them, so the writer sees them.

#include <foundation/Platform.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail {

// The bytes of a line of the cache on each platform of the project.
inline constexpr std::size_t own_line_bytes = 64;

// Stores one byte back in each line that holds one of the bytes from first on.  The byte
// lies in the range.  The accesses are atomic, so the compiler keeps the store of a value
// that did not change.
CRUCIBLE_INLINE void own_bytes_(std::uint8_t* first, std::size_t bytes) noexcept {
    std::size_t const address = __builtin_bit_cast(std::uintptr_t, first);
    for (std::size_t offset = 0; offset < bytes; offset += own_line_bytes - (address + offset) % own_line_bytes) {
        std::uint8_t* const at = first + offset;
        __atomic_store_n(at, __atomic_load_n(at, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    }
}

// The same for the count elements from first on, for a container of the base that holds
// the right to them, also when it lent them to a reader as const.
template <class T>
CRUCIBLE_INLINE void own_elements_(T* first, std::size_t count) noexcept {
    own_bytes_(static_cast<std::uint8_t*>(static_cast<void*>(first)), count * sizeof(T));
}

}  // namespace detail

// An element whose bytes no second thread writes while a thread holds a view of it that can
// write.  An atomic cell deletes its copy, and so does a class that holds one.
template <class T>
concept OwnableElement = std::is_trivially_copyable_v<T> && std::is_trivially_copy_constructible_v<T>
                      && !std::is_const_v<T> && !std::is_volatile_v<T>;

// Complexity: one load and one store for each line of the view.
template <OwnableElement T, ::foundation::brand::IsBrand Brand, std::size_t Extent>
CRUCIBLE_INLINE void own_lines(ViewMut<T, Brand, Extent> view) noexcept {
    detail::own_elements_(first_of_(detail::BaseLayerRead{}, view), view.size());
}

}  // namespace foundation::core
