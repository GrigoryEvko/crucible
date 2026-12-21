#pragma once

// The memory forms of the level of a unit, over Views
// (foundation/os/MemoryForms.h).
//
//   copy_bytes_of_level(to, from)        the bytes of from in to, two runs of
//                                        one count, also when they overlap
//   fill_bytes_of_level(to, value)       value in each byte of to
//   compare_bytes_of_level(left, right)  the int of memcmp of two runs of one
//                                        count: the difference of the first
//                                        two different bytes, or 0
//   memory_stream_bytes()                the count from which a copy of two
//                                        runs apart stores past the caches,
//                                        the start fact of the memory forms,
//                                        or the largest count before its
//                                        start step and with no cache of
//                                        level 3
//
// The C symbols memcpy, memmove, memset and memcmp of a program run the forms
// of the level of its build (src/foundation/os/Memory.cpp).  These doors run
// the forms of the level of the unit that calls them, because the forms are in
// the inline namespace CRUCIBLE_SIMD_TARGET.  So a program with units of
// several levels runs the forms of each level, as the test of the memory
// forms does (test/foundation/test_os_memory.cpp).  Two counts that differ
// give LengthMismatch, and the copy then writes nothing.  Complexity: linear
// in the count.

#include <foundation/core/Region.h>
#include <foundation/os/MemoryForms.h>

#include <cstdint>

namespace foundation::os {

// The start fact of the memory forms of the library of the caller.  One
// acquire load.
[[nodiscard]] inline std::size_t memory_stream_bytes() noexcept {
    return __atomic_load_n(&detail::memory_stream_bytes_, __ATOMIC_ACQUIRE);
}

inline namespace CRUCIBLE_SIMD_TARGET {

[[nodiscard]] inline core::Result<core::Unit, core::LengthMismatch>
copy_bytes_of_level(core::View<std::uint8_t> to, core::View<std::uint8_t const> from) noexcept {
    if (to.size() != from.size()) return core::err(core::LengthMismatch{});
    detail::copy_bytes_(first_of_(core::detail::BaseLayerRead{}, to), first_of_(core::detail::BaseLayerRead{}, from),
                        to.size());
    return core::Unit{};
}

inline void fill_bytes_of_level(core::View<std::uint8_t> to, std::uint8_t value) noexcept {
    detail::fill_bytes_(first_of_(core::detail::BaseLayerRead{}, to), value, to.size());
}

[[nodiscard]] inline core::Result<int, core::LengthMismatch>
compare_bytes_of_level(core::View<std::uint8_t const> left, core::View<std::uint8_t const> right) noexcept {
    if (left.size() != right.size()) return core::err(core::LengthMismatch{});
    return detail::compare_bytes_(first_of_(core::detail::BaseLayerRead{}, left),
                                  first_of_(core::detail::BaseLayerRead{}, right), left.size());
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace foundation::os
