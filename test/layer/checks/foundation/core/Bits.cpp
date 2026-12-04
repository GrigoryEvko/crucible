// The compile-time checks of foundation/core/Bits.h.

#include <foundation/core/Bits.h>

#include <foundation/core/Domain.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::bits_checks {

template <class T>
[[nodiscard]] consteval bool holds(Option<T> result, T expected) {
    return result.is_some() && static_cast<Option<T>&&>(result).value_or(T{0}) == expected;
}

template <class T>
[[nodiscard]] consteval bool empty(Option<T> result) {
    return result.is_none();
}

// Each count of 0 is the width, and each count is an int.
static_assert(std::is_same_v<decltype(popcount(std::uint8_t{0})), int>);
static_assert(popcount(std::uint8_t{0}) == 0 && popcount(std::uint8_t{0xFF}) == 8);
static_assert(popcount(max_of<std::uint64_t>) == 64 && popcount(std::uint32_t{0x80000001u}) == 2);
static_assert(countl_zero(std::uint8_t{0}) == 8 && countl_zero(std::uint16_t{0}) == 16);
static_assert(countl_zero(std::uint32_t{0}) == 32 && countl_zero(std::uint64_t{0}) == 64);
static_assert(countr_zero(std::uint8_t{0}) == 8 && countr_zero(std::uint64_t{0}) == 64);
static_assert(countl_zero(std::uint8_t{1}) == 7 && countr_zero(std::uint8_t{0x80}) == 7);
static_assert(countl_zero(std::uint64_t{1} << 63) == 0 && countr_zero(std::uint64_t{1} << 63) == 63);
static_assert(countl_one(std::uint8_t{0xF0}) == 4 && countr_one(std::uint8_t{0x0F}) == 4);
static_assert(countl_one(max_of<std::uint16_t>) == 16 && countr_one(max_of<std::uint32_t>) == 32);
static_assert(countl_one(std::uint32_t{0}) == 0 && countr_one(std::uint64_t{0}) == 0);

static_assert(bit_width(std::uint8_t{0}) == 0 && bit_width(std::uint8_t{1}) == 1 && bit_width(std::uint8_t{255}) == 8);
static_assert(bit_width(std::uint64_t{1} << 40) == 41 && bit_width(max_of<std::uint64_t>) == 64);

static_assert(!has_single_bit(std::uint8_t{0}) && has_single_bit(std::uint8_t{1}) && has_single_bit(std::uint8_t{128}));
static_assert(!has_single_bit(std::uint8_t{3}) && !has_single_bit(max_of<std::uint64_t>));
static_assert(has_single_bit(std::uint64_t{1} << 63));

static_assert(bit_floor(std::uint8_t{0}) == 0 && bit_floor(std::uint8_t{1}) == 1
              && bit_floor(std::uint8_t{255}) == 128);
static_assert(bit_floor(max_of<std::uint64_t>) == std::uint64_t{1} << 63 && bit_floor(std::uint32_t{6}) == 4u);

// bit_ceil gives no value when the power is more than the maximum.
static_assert(holds(bit_ceil(std::uint8_t{0}), std::uint8_t{1}) && holds(bit_ceil(std::uint8_t{1}), std::uint8_t{1}));
static_assert(holds(bit_ceil(std::uint8_t{5}), std::uint8_t{8})
              && holds(bit_ceil(std::uint8_t{128}), std::uint8_t{128}));
static_assert(empty(bit_ceil(std::uint8_t{129})) && empty(bit_ceil(max_of<std::uint8_t>)));
static_assert(holds(bit_ceil(std::uint64_t{1} << 63), std::uint64_t{1} << 63));
static_assert(empty(bit_ceil((std::uint64_t{1} << 63) + 1)));

// ilog2 gives no value for 0, and its count is an int.
static_assert(empty(ilog2(std::uint8_t{0})) && holds(ilog2(std::uint8_t{1}), 0) && holds(ilog2(std::uint8_t{255}), 7));
static_assert(holds(ilog2(std::uint32_t{1024}), 10) && holds(ilog2(std::uint32_t{1023}), 9));
static_assert(holds(ilog2(max_of<std::uint64_t>), 63) && holds(ilog2(std::uint64_t{1} << 40), 40));

// align_up gives no value for an alignment that is not a power of two, and
// for a multiple past the maximum.
static_assert(holds(align_up(std::uint8_t{0}, std::uint8_t{64}), std::uint8_t{0}));
static_assert(holds(align_up(std::uint8_t{1}, std::uint8_t{64}), std::uint8_t{64}));
static_assert(holds(align_up(std::uint8_t{64}, std::uint8_t{64}), std::uint8_t{64}));
static_assert(holds(align_up(std::uint8_t{192}, std::uint8_t{64}), std::uint8_t{192}));
static_assert(empty(align_up(std::uint8_t{193}, std::uint8_t{64}))
              && empty(align_up(std::uint8_t{5}, std::uint8_t{0})));
static_assert(empty(align_up(std::uint8_t{5}, std::uint8_t{3})) && empty(align_up(std::uint8_t{5}, std::uint8_t{96})));
static_assert(holds(align_up(max_of<std::uint64_t>, std::uint64_t{1}), max_of<std::uint64_t>));
static_assert(empty(align_up(max_of<std::uint64_t>, std::uint64_t{2})));
static_assert(holds(align_up(std::uint64_t{1}, std::uint64_t{1} << 63), std::uint64_t{1} << 63));
static_assert(empty(align_up((std::uint64_t{1} << 63) + 1, std::uint64_t{1} << 63)));

// strict_align_up gives the multiple of align_up.  An alignment that is not a
// power of two and a multiple past the maximum end the process, so their
// calls are no constants.
template <auto Value, auto Alignment>
concept AlignsStrictlyAsConstant = requires {
    typename std::integral_constant<decltype(Value), ::foundation::core::strict_align_up(Value, Alignment)>;
};
static_assert(strict_align_up(std::uint8_t{1}, std::uint8_t{64}) == std::uint8_t{64});
static_assert(strict_align_up(std::uint8_t{192}, std::uint8_t{64}) == std::uint8_t{192});
static_assert(strict_align_up(max_of<std::uint64_t>, std::uint64_t{1}) == max_of<std::uint64_t>);
static_assert(AlignsStrictlyAsConstant<std::uint8_t{192}, std::uint8_t{64}>
              && !AlignsStrictlyAsConstant<std::uint8_t{193}, std::uint8_t{64}>
              && !AlignsStrictlyAsConstant<std::uint8_t{5}, std::uint8_t{3}>
              && !AlignsStrictlyAsConstant<std::uint8_t{5}, std::uint8_t{0}>);

// A rotation takes each count modulo the width, and a negative count turns
// the other way.
static_assert(rotl(std::uint8_t{0x81}, 1) == 0x03 && rotr(std::uint8_t{0x81}, 1) == 0xC0);
static_assert(rotl(std::uint8_t{0x81}, 9) == 0x03 && rotl(std::uint8_t{0x81}, -1) == 0xC0);
static_assert(rotl(std::uint8_t{0x81}, 0) == 0x81 && rotl(std::uint8_t{0x81}, 8) == 0x81);
static_assert(rotl(std::uint64_t{1}, 63) == std::uint64_t{1} << 63
              && rotr(std::uint64_t{1}, 1) == std::uint64_t{1} << 63);
static_assert(rotl(std::uint32_t{0x12345678u}, min_of<int>) == 0x12345678u);
static_assert(rotr(std::uint32_t{0x12345678u}, min_of<int>) == 0x12345678u);
static_assert(rotl(std::uint16_t{0x8001}, max_of<int>) == rotr(std::uint16_t{0x8001}, 1));

static_assert(low_mask<std::uint8_t>(0) == 0 && low_mask<std::uint8_t>(-5) == 0 && low_mask<std::uint8_t>(3) == 7);
static_assert(low_mask<std::uint8_t>(8) == 255 && low_mask<std::uint8_t>(max_of<int>) == 255);
static_assert(low_mask<std::uint64_t>(63) == max_of<std::uint64_t> >> 1);
static_assert(low_mask<std::uint64_t>(64) == max_of<std::uint64_t> && low_mask<std::uint64_t>(min_of<int>) == 0);

// byteswap takes a signed value too, and one byte does not change.
static_assert(byteswap(std::uint8_t{0xAB}) == 0xAB && byteswap(std::int8_t{-2}) == -2);
static_assert(byteswap(std::uint16_t{0x1234}) == 0x3412 && byteswap(std::uint32_t{0x12345678u}) == 0x78563412u);
static_assert(byteswap(std::uint64_t{0x0102030405060708u}) == std::uint64_t{0x0807060504030201u});
static_assert(byteswap(std::int16_t{0x0080}) == min_of<std::int16_t> && byteswap(-1) == -1);

// The proof over each byte (foundation/core/Domain.h): each bit form against
// a model that reads one bit at a time.  test/foundation/test_core_scalar_bits.cpp
// reads each 8-bit and each 16-bit value at run time against the same model,
// so this file keeps the bytes and the edge counts of a rotation.

// The bit at position of value.
[[nodiscard]] consteval bool has_bit(unsigned value, int position) noexcept { return ((value >> position) & 1U) != 0; }

// The counts of the model: the one bits, the zero bits above the highest one
// bit, and the zero bits below the lowest one bit.
[[nodiscard]] consteval bool counts_bits(std::uint8_t value) noexcept {
    int ones = 0;
    int leading = 0;
    int trailing = 0;
    for (int position = 0; position < 8; ++position)
        ones += has_bit(value, position) ? 1 : 0;
    for (int position = 7; position >= 0 && !has_bit(value, position); --position)
        ++leading;
    for (int position = 0; position < 8 && !has_bit(value, position); ++position)
        ++trailing;
    int const width = 8 - leading;
    unsigned const floor = width == 0 ? 0U : 1U << (width - 1);
    unsigned const ceiling = value <= 1 ? 1U : (floor == value ? floor : floor << 1);
    bool const holds_ceiling =
        ceiling > 0xFFU ? bit_ceil(value).is_none() : holds(bit_ceil(value), static_cast<std::uint8_t>(ceiling));
    bool const holds_log = value == 0 ? ilog2(value).is_none() : holds(ilog2(value), width - 1);
    return popcount(value) == ones && countl_zero(value) == leading && countr_zero(value) == trailing
        && countl_one(static_cast<std::uint8_t>(~value)) == leading
        && countr_one(static_cast<std::uint8_t>(~value)) == trailing && bit_width(value) == width
        && has_single_bit(value) == (ones == 1) && unsigned{bit_floor(value)} == floor && holds_ceiling && holds_log;
}

// A rotation by count puts the bit at position i at position (i + count)
// modulo 8, for a negative count too.
[[nodiscard]] consteval bool rotates(std::uint8_t value, int count) noexcept {
    unsigned left = 0;
    unsigned right = 0;
    int const step = ((count % 8) + 8) % 8;
    for (int position = 0; position < 8; ++position) {
        if (!has_bit(value, position)) continue;
        left |= 1U << ((position + step) % 8);
        right |= 1U << ((position + 8 - step) % 8);
    }
    return unsigned{rotl(value, count)} == left && unsigned{rotr(value, count)} == right;
}

inline constexpr auto holds_at_each_byte = [](std::uint8_t value) noexcept {
    return counts_bits(value) && rotates(value, 0) && rotates(value, 1) && rotates(value, -1) && rotates(value, 7)
        && rotates(value, 8) && rotates(value, 9) && rotates(value, min_of<int>) && rotates(value, max_of<int>);
};
constexpr auto each_byte = for_each_value<std::uint8_t, holds_at_each_byte>();
static_assert(each_byte.holds(), each_byte.report());

}  // namespace foundation::core::detail::bits_checks
