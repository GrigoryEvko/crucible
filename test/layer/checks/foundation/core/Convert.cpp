// The compile-time checks of foundation/core/Convert.h.

#include <foundation/core/Convert.h>

#include <foundation/core/Domain.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::convert_checks {

template <class T>
[[nodiscard]] consteval bool holds(Option<T> result, T expected) {
    return result.is_some() && static_cast<Option<T>&&>(result).value_or(T{0}) == expected;
}

// narrow of an integer.
static_assert(holds(narrow<std::uint8_t>(255), std::uint8_t{255}) && narrow<std::uint8_t>(256).is_none());
static_assert(narrow<std::uint8_t>(-1).is_none() && holds(narrow<std::int8_t>(-128), std::int8_t{-128}));
static_assert(narrow<std::int64_t>(max_of<std::uint64_t>).is_none());
static_assert(holds(narrow<std::uint64_t>(std::int8_t{5}), std::uint64_t{5}));
static_assert(std::is_same_v<decltype(narrow<std::uint16_t>(1)), Option<std::uint16_t>>);

// narrow of a float truncates toward zero, and gives no value for a NaN, an
// infinity and a value out of range.
static_assert(holds(narrow<int>(2.9), 2) && holds(narrow<int>(-2.9), -2) && holds(narrow<int>(-0.0), 0));
static_assert(holds(narrow<int>(-2147483648.9), min_of<int>) && narrow<int>(-2147483649.0).is_none());
static_assert(holds(narrow<int>(2147483647.9), max_of<int>) && narrow<int>(2147483648.0).is_none());
static_assert(narrow<int>(quiet_nan_of<double>).is_none() && narrow<int>(infinity_of<double>).is_none());
static_assert(narrow<int>(-infinity_of<double>).is_none() && narrow<unsigned>(-1.0).is_none());
static_assert(holds(narrow<unsigned>(-0.5), 0u) && holds(narrow<std::uint8_t>(255.5f), std::uint8_t{255}));
static_assert(narrow<std::int64_t>(9223372036854775808.0).is_none());
static_assert(holds(narrow<std::int64_t>(-9223372036854775808.0), min_of<std::int64_t>));
static_assert(narrow<std::uint64_t>(18446744073709551616.0).is_none());
static_assert(holds(narrow<int>(-2147483648.0f), min_of<int>) && narrow<int>(2147483648.0f).is_none());
static_assert(truncation_upper<std::int32_t, double> > 2147483647.0);
static_assert(truncation_upper<std::uint64_t, float> > 1.8e19f);

// The other conversions.
static_assert(wrapping_narrow<std::uint8_t>(300) == 44 && wrapping_narrow<std::int8_t>(255) == -1);
static_assert(saturating_narrow<std::int16_t>(std::int64_t{100000}) == max_of<std::int16_t>);
static_assert(saturating_narrow<std::int16_t>(std::int64_t{-100000}) == min_of<std::int16_t>);
static_assert(saturating_narrow<std::uint8_t>(-1) == 0 && saturating_narrow<std::uint8_t>(7) == 7);
static_assert(saturating_narrow<int>(quiet_nan_of<double>) == 0 && saturating_narrow<int>(1e30) == max_of<int>);
static_assert(saturating_narrow<int>(-infinity_of<float>) == min_of<int> && saturating_narrow<int>(-2.5) == -2);
static_assert(widen<std::uint64_t>(std::uint32_t{7}) == 7u && widen<std::int64_t>(std::uint32_t{7}) == 7);
static_assert(widen<double>(std::int32_t{-7}) < -6.5 && widen<double>(1.5f) > 1.25);

// The proof over each byte of each sign (foundation/core/Domain.h): each
// conversion to each integer type of 8 and 16 bits against the range compare
// and the modulo in 64 bits.  test/foundation/test_core_scalar_convert.cpp
// reads each value of 8 and 16 bits at run time against the same model.
template <class To, class From>
[[nodiscard]] consteval bool converts(From value) noexcept {
    std::int64_t const exact = value;
    bool const fits_to = exact >= std::int64_t{min_of<To>} && exact <= std::int64_t{max_of<To>};
    std::int64_t const modulus = std::int64_t{1} << bits_of<To>;
    std::int64_t low_bits = exact % modulus;
    if (low_bits < 0) low_bits += modulus;
    if (low_bits > std::int64_t{max_of<To>}) low_bits -= modulus;
    std::int64_t const clamped = exact < std::int64_t{min_of<To>} ? std::int64_t{min_of<To>}
                               : exact > std::int64_t{max_of<To>} ? std::int64_t{max_of<To>}
                                                                  : exact;
    bool const holds_narrow = fits_to ? holds(narrow<To>(value), static_cast<To>(exact)) : narrow<To>(value).is_none();
    return holds_narrow && fits<To>(value) == fits_to && std::int64_t{wrapping_narrow<To>(value)} == low_bits
        && std::int64_t{saturating_narrow<To>(value)} == clamped;
}

template <class From>
inline constexpr auto converts_each_byte = [](From value) noexcept {
    return converts<std::int8_t>(value) && converts<std::uint8_t>(value) && converts<std::int16_t>(value)
        && converts<std::uint16_t>(value) && std::int64_t{widen<std::int32_t>(value)} == std::int64_t{value};
};
constexpr auto each_unsigned_byte = for_each_value<std::uint8_t, converts_each_byte<std::uint8_t>>();
static_assert(each_unsigned_byte.holds(), each_unsigned_byte.report());
constexpr auto each_signed_byte = for_each_value<std::int8_t, converts_each_byte<std::int8_t>>();
static_assert(each_signed_byte.holds(), each_signed_byte.report());

// The edges of the 16-bit types.
static_assert(converts<std::int8_t>(std::int16_t{-129}) && converts<std::uint8_t>(std::int16_t{-1}));
static_assert(converts<std::int8_t>(std::uint16_t{0xFFFF}) && converts<std::int16_t>(std::uint16_t{0x8000}));
static_assert(converts<std::uint16_t>(std::int16_t{-32768}) && converts<std::uint8_t>(std::uint16_t{256}));

}  // namespace foundation::core::detail::convert_checks
