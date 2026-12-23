#pragma once

// The bodies of the memory floor for a run-time count
// (foundation/core/MemoryCalls.h) with the forms, and the kept clear.
//
//   clear_kept(first, count)   zero in each of the count bytes from first,
//                              with stores that the optimizer keeps

#include <foundation/core/MemoryCalls.h>
#include <foundation/core/MemoryForms.h>

#include <cstddef>
#include <cstdint>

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
// count is one call of the body.  The clear of a secret must lose neither arm,
// so the question about the count is is_known_count_
// (foundation/core/MemoryCalls.h), which keeps both.  The caller gives a first
// byte that is not null and a count that is not zero.  Complexity: linear in the
// count.
[[gnu::always_inline]] inline void clear_kept(void* first, std::size_t count) noexcept {
    unsigned char* const bytes = static_cast<unsigned char*>(first);
    if (detail::is_known_count_(count) && count <= 8 * detail::kMemoryChunkBytes) {
        detail::fill_bytes_(bytes, 0, count);
    } else {
        detail::fill_bytes_out_(bytes, 0, count);
    }
    auto* const region = __builtin_bit_cast(unsigned char const(*)[], static_cast<void const*>(first));
    __asm__ __volatile__("" : : "m"(*region));
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace foundation::os
