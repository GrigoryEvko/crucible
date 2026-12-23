#pragma once

// The declarations of the bodies of the memory floor for a run-time count.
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
// The header holds no form, so a header that most units include can call a body
// without the compile time of foundation/core/MemoryForms.h.  equal_bytes_ chooses
// between the units of GCC in line and the call of the equality.

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The answer of the equality of two runs.  It holds bits that are 0 for two equal
// runs.  Other bits give no order, so the type has one question and no conversion.
// It passes in one register, as the int of a compare does.  A body that gives a bool
// would compare the bits itself, and a build with -fharden-compares makes such a
// compare two times.  With this type the caller makes the one compare.
class RunEquality final {
public:
    explicit constexpr RunEquality(std::uint64_t unequal_bits) noexcept : unequal_bits_{unequal_bits} {}

    [[nodiscard]] constexpr bool is_equal() const noexcept { return unequal_bits_ == 0; }

private:
    std::uint64_t unequal_bits_{1};
};

}  // namespace foundation::os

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
// The equality.  It searches no first difference, so a caller that needs no order
// takes it.
[[nodiscard, gnu::visibility("hidden")]] RunEquality
equate_bytes_out_(unsigned char const* left, unsigned char const* right, std::size_t size) noexcept;

// True when the size bytes at left and at right are the same.  A count that GCC
// knows takes the units of a memcmp in line when it is at most KnownBytes, and each
// unit of a literal is then a constant of its compare.  Each other count is one call
// of the equality.
template <std::size_t KnownBytes>
[[nodiscard, gnu::always_inline]] inline bool equal_bytes_(void const* left, void const* right,
                                                           std::size_t size) noexcept {
    if (__builtin_constant_p(size) && size <= KnownBytes) return __builtin_memcmp(left, right, size) == 0;
    return equate_bytes_out_(static_cast<unsigned char const*>(left), static_cast<unsigned char const*>(right), size)
        .is_equal();
}

}  // namespace foundation::os::detail
