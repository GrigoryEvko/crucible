#pragma once

// The bodies of the memory floor for a run-time count, and the kept clear.
//
// Each body stands one time in the library foundation_memory
// (src/foundation/os/Memory.cpp), at the level of the build, beside the C
// symbols memcpy, memmove, memset and memcmp.  The typed entries of
// foundation/core/MemoryRuns.h call them.  A body makes the checks of its
// build that the C symbols make (MemoryProfile of
// foundation/core/MemoryForms.h): a copy of two ranges apart ends the process
// when the ranges overlap, and each body compares its ranges with the shadow
// of AddressSanitizer.  The lean build compiles none of these checks.
//
//   clear_kept(first, count)   zero in each of the count bytes from first,
//                              with stores that the optimizer keeps

#include <foundation/core/MemoryForms.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

// The copies of two ranges apart, one for each class of stores.  The caller
// proves that the ranges share no byte.
[[gnu::visibility("hidden")]] void copy_apart_by_fact_out_(unsigned char* to, unsigned char const* from,
                                                           std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void copy_apart_through_caches_out_(unsigned char* to, unsigned char const* from,
                                                                  std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void copy_apart_past_caches_out_(unsigned char* to, unsigned char const* from,
                                                               std::size_t size) noexcept;
// The copy of two ranges that can overlap.
[[gnu::visibility("hidden")]] void move_bytes_out_(unsigned char* to, unsigned char const* from,
                                                   std::size_t size) noexcept;
// The fills, through the caches and past them.
[[gnu::visibility("hidden")]] void fill_bytes_out_(unsigned char* to, unsigned char value, std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void fill_past_caches_out_(unsigned char* to, unsigned char value,
                                                         std::size_t size) noexcept;
// The copy and the fill past the caches with no fence.  The caller fences the
// stores before a later store that another thread reads.
[[gnu::visibility("hidden")]] void copy_apart_unfenced_out_(unsigned char* to, unsigned char const* from,
                                                            std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void fill_unfenced_out_(unsigned char* to, unsigned char value,
                                                      std::size_t size) noexcept;
// The compare, with the int of memcmp.
[[nodiscard, gnu::visibility("hidden")]] int compare_bytes_out_(unsigned char const* left, unsigned char const* right,
                                                                std::size_t size) noexcept;

}  // namespace foundation::os::detail

namespace foundation::os {

inline namespace CRUCIBLE_SIMD_TARGET {

// Writes zero to the count bytes from first, and then reads the bytes in an
// empty asm statement.  The operand of the statement has the type of an array
// of unknown bound of unsigned char, which GCC reads as an access of unknown
// length (the GCC manual, "Extended Asm").  Thus the stores of the clear stay
// live, also where the life of the object ends after the clear, and
// dead-store elimination keeps them.  The statement reads only the cleared
// bytes, so each other value stays in its register.  The bit cast gives the
// operand its pointer type with no reinterpret_cast.  A count that GCC knows
// and that is at most eight chunks takes its stores in line, and each other
// count is one call of the body.  The caller gives a first byte that is not
// null and a count that is not zero.  Complexity: linear in the count.
[[gnu::always_inline]] inline void clear_kept(void* first, std::size_t count) noexcept {
    unsigned char* const bytes = static_cast<unsigned char*>(first);
    if (__builtin_constant_p(count) && count <= 8 * detail::kMemoryChunkBytes) {
        detail::fill_bytes_(bytes, 0, count);
    } else {
        detail::fill_bytes_out_(bytes, 0, count);
    }
    auto* const region = __builtin_bit_cast(unsigned char const(*)[], static_cast<void const*>(first));
    __asm__ __volatile__("" : : "m"(*region));
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace foundation::os
