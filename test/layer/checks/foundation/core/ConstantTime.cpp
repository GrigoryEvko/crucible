// The compile-time checks of foundation/core/ConstantTime.h.

#include <foundation/core/ConstantTime.h>

#include <foundation/core/Domain.h>
#include <foundation/core/Number.h>

#include <cstdint>

namespace constant_time_checks {

namespace ct = ::foundation::core::ct;
using ::foundation::core::for_each_pair;
using ::foundation::core::for_each_value;
using ::foundation::core::max_of;

// The proofs over each input of a domain (foundation/core/Domain.h).  The
// oracle of each form is the plain compare or the plain select, which a
// form of constant time must not use on a secret.  The domains of 16 bits,
// and select and cswap over each pair of bytes, cost more than 3 s of
// compile here, so test/fixy/test_constant_time.cpp proves them at run time
// with the same oracles.

// mask_from_bit reads only the low bit: each bit for an odd input, and no
// bit for an even input.  is_zero gives 1 for zero and 0 for each other
// value, and is_zero_without_compare gives the same answer as a bool.
template <class T>
[[nodiscard]] consteval bool masks_and_tests_zero(T value) noexcept {
    bool const is_zero = value == T{0};
    return ct::mask_from_bit(value) == ((value & 1U) != 0U ? max_of<T> : T{0})
        && ct::is_zero(value) == (is_zero ? T{1} : T{0}) && ct::detail::is_zero_without_compare(value) == is_zero;
}
inline constexpr auto masks_and_tests_each_byte = [](std::uint8_t value) noexcept {
    return masks_and_tests_zero(value);
};
constexpr auto each_byte = for_each_value<std::uint8_t, masks_and_tests_each_byte>();
static_assert(each_byte.holds(), each_byte.report());
static_assert(masks_and_tests_zero(std::uint16_t{0}) && masks_and_tests_zero(std::uint16_t{1}));
static_assert(masks_and_tests_zero(std::uint16_t{0x8000}) && masks_and_tests_zero(std::uint16_t{0xFFFF}));
static_assert(masks_and_tests_zero(std::uint16_t{0x7FFF}) && masks_and_tests_zero(std::uint16_t{0xFFFE}));

// less gives 1 exactly when the first value is less than the second, for
// each pair of bytes.  A subtraction of one width loses the borrow, so the
// high bit of a - b is wrong for some pair of each width.
inline constexpr auto orders_each_pair = [](std::uint8_t first, std::uint8_t second) noexcept {
    return ct::less(first, second) == (first < second ? std::uint8_t{1} : std::uint8_t{0});
};
constexpr auto each_ordered_pair = for_each_pair<std::uint8_t, std::uint8_t, orders_each_pair>();
static_assert(each_ordered_pair.holds(), each_ordered_pair.report());
static_assert(ct::less(std::uint16_t{0x7FFF}, std::uint16_t{0x8000}) == 1U);
static_assert(ct::less(std::uint16_t{0x8000}, std::uint16_t{0x7FFF}) == 0U);
static_assert(ct::less(std::uint16_t{0}, std::uint16_t{0xFFFF}) == 1U);
static_assert(ct::less(std::uint16_t{0xFFFF}, std::uint16_t{0xFFFF}) == 0U);

// select gives the first value for an odd bit and the second for an even
// bit, and cswap swaps the two values exactly for an odd bit, at 8 and 16
// bits too.
template <class T>
[[nodiscard]] consteval bool selects_by(T bit, T first, T second) noexcept {
    bool const is_odd = (bit & 1U) != 0U;
    T left = first;
    T right = second;
    ct::cswap(bit, left, right);
    return ct::select(bit, first, second) == (is_odd ? first : second) && left == (is_odd ? second : first)
        && right == (is_odd ? first : second);
}
static_assert(selects_by<std::uint8_t>(1, 0xA5, 0x5A) && selects_by<std::uint8_t>(0, 0xA5, 0x5A));
static_assert(selects_by<std::uint8_t>(0xFF, 0, 0xFF) && selects_by<std::uint8_t>(0xFE, 0, 0xFF));
static_assert(selects_by<std::uint16_t>(1, 0xA55A, 0x5AA5) && selects_by<std::uint16_t>(0, 0xA55A, 0x5AA5));
static_assert(selects_by<std::uint16_t>(0xFFFF, 0, 0xFFFF) && selects_by<std::uint16_t>(0x8000, 0, 0xFFFF));

}  // namespace constant_time_checks
