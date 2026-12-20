// Tests of foundation/core/Bits.h at run time.  Each operation is compared
// with a model that reads one bit at a time: over each 8-bit value, each
// 16-bit value, and the values of 32 and 64 bits of a property
// (fixy/check/Property.h), which shrinks a failure to a small value.  A
// rotation is compared for a set of counts that holds the negative counts,
// the counts past the width and the limits of int.  On x86_64 a unit built
// for x86-64 runs the SWAR form of popcount beside the unit of the build
// (popcount_units.h).  The shifts of 128 bits of foundation/core/WideShift.h
// are compared with the same model and with the raw shift.

#include <foundation/core/Bits.h>

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/WideShift.h>

#include "popcount_units.h"
#include "property_main.h"

#include <cstdint>

namespace {

namespace core = ::foundation::core;
using core::Option;
using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using Test = ::fixy::TestRunnerCtx;

// The value, through a call that the optimizer cannot read, so each
// operation runs at run time.
template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

template <class T>
[[nodiscard]] bool bit_at(T value, int position) noexcept {
    return static_cast<T>(value >> position) % 2 == 1;
}

template <class T>
[[nodiscard]] T with_bit(T value, int position) noexcept {
    return static_cast<T>(value | static_cast<T>(T{1} << position));
}

template <class T>
[[nodiscard]] int model_popcount(T value) noexcept {
    int count = 0;
    for (int position = 0; position < core::bits_of<T>; ++position) {
        count += bit_at(value, position) ? 1 : 0;
    }
    return count;
}

template <class T>
[[nodiscard]] int model_countl_zero(T value) noexcept {
    int count = 0;
    for (int position = core::bits_of<T> - 1; position >= 0 && !bit_at(value, position); --position) {
        ++count;
    }
    return count;
}

template <class T>
[[nodiscard]] int model_countr_zero(T value) noexcept {
    int count = 0;
    for (int position = 0; position < core::bits_of<T> && !bit_at(value, position); ++position) {
        ++count;
    }
    return count;
}

// The rotation to the left by count: bit i of the result is bit i - count of
// the value, modulo the width.  The count is widened first, so its negation
// and its remainder cannot overflow.
template <class T>
[[nodiscard]] T model_rotl(T value, long long count) noexcept {
    long long const width = core::bits_of<T>;
    long long const step = ((count % width) + width) % width;
    T result{0};
    for (int position = 0; position < core::bits_of<T>; ++position) {
        auto const source = static_cast<int>((position - step + width) % width);
        if (bit_at(value, source)) result = with_bit(result, position);
    }
    return result;
}

template <class T>
[[nodiscard]] T model_low_mask(int count) noexcept {
    T result{0};
    for (int position = 0; position < count && position < core::bits_of<T>; ++position) {
        result = with_bit(result, position);
    }
    return result;
}

template <class T>
[[nodiscard]] T model_byteswap(T value) noexcept {
    T result{0};
    int const bytes = core::bits_of<T> / 8;
    for (int byte = 0; byte < bytes; ++byte) {
        for (int bit = 0; bit < 8; ++bit) {
            if (bit_at(value, byte * 8 + bit)) result = with_bit(result, (bytes - 1 - byte) * 8 + bit);
        }
    }
    return result;
}

// The counts of a rotation and a mask: each count from -130 to 130, and the
// limits of int with the count next to each limit.
template <class Body>
void for_each_count(Body&& body) {
    for (int count = -130; count <= 130; ++count) {
        body(count);
    }
    body(core::min_of<int>);
    body(core::min_of<int> + 1);
    body(core::max_of<int> - 1);
    body(core::max_of<int>);
}

// True when each count of the bits of value agrees with the model.
template <class T>
[[nodiscard]] bool agrees_on_counts(T value) noexcept {
    int const width = core::bits_of<T>;
    int const ones = model_popcount(value);
    int const leading = model_countl_zero(value);
    if (core::popcount(opaque(value)) != ones) return false;
    if (core::countl_zero(opaque(value)) != leading) return false;
    if (core::countr_zero(opaque(value)) != model_countr_zero(value)) return false;
    if (core::countl_one(opaque(value)) != model_countl_zero(static_cast<T>(~value))) return false;
    if (core::countr_one(opaque(value)) != model_countr_zero(static_cast<T>(~value))) return false;
    if (core::bit_width(opaque(value)) != width - leading) return false;
    if (core::has_single_bit(opaque(value)) != (ones == 1)) return false;

    // The floor is the highest one bit alone, and the ceiling is the next
    // power when the value is not a power, or no value past the top bit.
    T const floor = value == T{0} ? T{0} : with_bit(T{0}, width - 1 - leading);
    if (core::bit_floor(opaque(value)) != floor) return false;
    Option<T> ceiling = core::bit_ceil(opaque(value));
    bool is_ceiling = false;
    if (value <= T{1}) {
        is_ceiling = ceiling.is_some() && static_cast<Option<T>&&>(ceiling).value_or(T{0}) == T{1};
    } else if (ones == 1) {
        is_ceiling = ceiling.is_some() && static_cast<Option<T>&&>(ceiling).value_or(T{0}) == value;
    } else if (leading == 0) {
        is_ceiling = ceiling.is_none();
    } else {
        T const next = with_bit(T{0}, width - leading);
        is_ceiling = ceiling.is_some() && static_cast<Option<T>&&>(ceiling).value_or(T{0}) == next;
    }
    return is_ceiling && core::byteswap(opaque(value)) == model_byteswap(value);
}

// True when each rotation of value agrees with the model.
template <class T>
[[nodiscard]] bool agrees_on_rotations(T value) noexcept {
    bool is_agreed = true;
    for_each_count([value, &is_agreed](int count) {
        T const left = model_rotl(value, count);
        T const right = model_rotl(value, -static_cast<long long>(count));
        is_agreed = is_agreed && core::rotl(opaque(value), opaque(count)) == left
                 && core::rotr(opaque(value), opaque(count)) == right;
    });
    return is_agreed;
}

template <class T>
void check_masks() {
    auto const check = [](int count) {
        CRUCIBLE_FATAL_INVARIANT(core::low_mask<T>(opaque(count)) == model_low_mask<T>(count));
    };
    for_each_count(check);
}

void test_each_value_of_8_and_16_bits(Test const& test, PropertyPlan const& plan) {
    for (int value = 0; value < 256; ++value) {
        CRUCIBLE_FATAL_INVARIANT(agrees_on_counts(static_cast<std::uint8_t>(value)));
        CRUCIBLE_FATAL_INVARIANT(agrees_on_rotations(static_cast<std::uint8_t>(value)));
    }
    for (int value = 0; value < 65536; ++value) {
        CRUCIBLE_FATAL_INVARIANT(agrees_on_counts(static_cast<std::uint16_t>(value)));
    }
    property(test, plan, "the rotations of 16 bits agree with the model", RunCount{4096}, [](Draw& draw) noexcept {
        return agrees_on_rotations(draw.integer<std::uint16_t>(0, core::max_of<std::uint16_t>));
    });
}

// The counts of the values of each magnitude, which reach the values with
// many leading zeros, agree with the model.  The rotations take one run of
// 100.
void test_drawn_values_of_32_and_64_bits(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "the counts of 32 and 64 bits agree with the model", RunCount{100000},
             [](Draw& draw) noexcept {
                 std::uint64_t const wide = draw.magnitude<std::uint64_t>();
                 std::uint32_t const half = draw.magnitude<std::uint32_t>();
                 return agrees_on_counts(wide) && agrees_on_counts(half);
             });
    property(test, plan, "the rotations of 32 and 64 bits agree with the model", RunCount{1000},
             [](Draw& draw) noexcept {
                 std::uint64_t const wide = draw.magnitude<std::uint64_t>();
                 std::uint32_t const half = draw.magnitude<std::uint32_t>();
                 return agrees_on_rotations(wide) && agrees_on_rotations(half);
             });
    CRUCIBLE_FATAL_INVARIANT(agrees_on_counts(core::max_of<std::uint64_t>));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_counts(core::max_of<unsigned long long>));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_counts(std::uint64_t{0}));
}

using Wide = core::WideWord;

// The word of 128 bits with the halves high and low.
[[nodiscard]] constexpr Wide wide_of(std::uint64_t high, std::uint64_t low) noexcept {
    return (Wide{high} << 64U) | low;
}

// The shifts of 128 bits, one bit at a time: bit i of the left shift is bit
// i - count of the value, and bit i of the right shift is bit i + count.  A
// count of 0 or less gives the value, and a count of 128 or more gives 0.
[[nodiscard]] Wide model_shift_left_wide(Wide value, int count) noexcept {
    if (count <= 0) return value;
    Wide result{0};
    for (int position = count; position < 128; ++position) {
        if (((value >> (position - count)) & 1U) != 0) result |= Wide{1} << position;
    }
    return result;
}

[[nodiscard]] Wide model_shift_right_wide(Wide value, int count) noexcept {
    if (count <= 0) return value;
    Wide result{0};
    for (int position = 0; position + count < 128; ++position) {
        if (((value >> (position + count)) & 1U) != 0) result |= Wide{1} << position;
    }
    return result;
}

// True when the two shift doors agree with the model, and with the raw shift
// for each count from 0 to 127.
[[nodiscard]] bool agrees_on_wide_shifts(Wide value, int count) noexcept {
    Wide const left = core::shift_left_wide(opaque(value), opaque(count));
    Wide const right = core::shift_right_wide(opaque(value), opaque(count));
    bool is_agreed = left == model_shift_left_wide(value, count) && right == model_shift_right_wide(value, count);
    if (count >= 0 && count < 128) is_agreed = is_agreed && left == (value << count) && right == (value >> count);
    return is_agreed;
}

// The shift doors of 128 bits, which make no call of the support library on
// any target, give the bits of the model: each count from -2 to 130 and the
// limits of int for a table of values, and drawn values and counts.
void test_wide_shifts(Test const& test, PropertyPlan const& plan) {
    core::FixedArray<Wide, 8> const values{Wide{0},
                                           Wide{1},
                                           ~Wide{0},
                                           wide_of(std::uint64_t{1} << 63U, 0),
                                           wide_of(0x5555555555555555ULL, 0x5555555555555555ULL),
                                           wide_of(0xAAAAAAAAAAAAAAAAULL, 0xAAAAAAAAAAAAAAAAULL),
                                           wide_of(0, ~std::uint64_t{0}),
                                           wide_of(0x0123456789ABCDEFULL, 0xFEDCBA9876543210ULL)};
    core::FixedArray<int, 4> const limits{core::min_of<int>, core::min_of<int> + 1, core::max_of<int> - 1,
                                          core::max_of<int>};
    for (Wide const value : values) {
        for (int count = -2; count <= 130; ++count) {
            CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_shifts(value, count));
        }
        for (int const count : limits) {
            CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_shifts(value, count));
        }
    }
    property(test, plan, "the shifts of 128 bits agree with the model and with the raw shift", RunCount{20000},
             [](Draw& draw) noexcept {
                 Wide const value = wide_of(draw.word(), draw.word());
                 return agrees_on_wide_shifts(value, draw.integer<int>(-8, 136));
             });
}

// The SWAR form of popcount, which each level below x86-64-v2 takes, gives
// the count of the model and of the door of this unit, so each level gives
// the same bits: each value of 16 bits, each single bit, each mask of the low
// bits and their complements, a table of patterns, and drawn words of 64
// bits.  The baseline unit compiles for x86-64, so the form runs in each
// build on x86_64.
void test_baseline_popcount(Test const& test, PropertyPlan const& plan) {
#if CRUCIBLE_TEST_HAS_BASELINE_UNIT
    CRUCIBLE_FATAL_INVARIANT(::crucible::test::is_baseline_unit_swar());
    auto const agrees = [](std::uint64_t value) noexcept {
        int const swar = ::crucible::test::popcount_of_baseline_unit(opaque(value));
        return swar == model_popcount(value) && swar == core::popcount(opaque(value));
    };
    for (std::uint64_t value = 0; value < 65536; ++value) {
        CRUCIBLE_FATAL_INVARIANT(agrees(value));
    }
    for (int position = 0; position < 64; ++position) {
        std::uint64_t const bit = std::uint64_t{1} << position;
        std::uint64_t const low = bit - 1U;
        CRUCIBLE_FATAL_INVARIANT(agrees(bit) && agrees(low) && agrees(~bit) && agrees(~low));
    }
    core::FixedArray<std::uint64_t, 6> const patterns{0x5555555555555555ULL, 0xAAAAAAAAAAAAAAAAULL,
                                                      0x0101010101010101ULL, 0xFF00FF00FF00FF00ULL,
                                                      0x8000000000000001ULL, core::max_of<std::uint64_t>};
    for (std::uint64_t const pattern : patterns) {
        CRUCIBLE_FATAL_INVARIANT(agrees(pattern));
    }
    property(test, plan, "the SWAR popcount of 64 bits agrees with the model and with the door", RunCount{100000},
             [&agrees](Draw& draw) noexcept { return agrees(draw.word()); });
#else
    static_cast<void>(test);
    static_cast<void>(plan);
#endif
}

void test_masks_and_signed_byteswap(Test const& test, PropertyPlan const& plan) {
    check_masks<std::uint8_t>();
    check_masks<std::uint16_t>();
    check_masks<std::uint32_t>();
    check_masks<std::uint64_t>();
    for (int value = -128; value < 128; ++value) {
        auto const byte = static_cast<std::int8_t>(value);
        CRUCIBLE_FATAL_INVARIANT(core::byteswap(opaque(byte)) == byte);
    }
    property(test, plan, "byteswap of a signed value agrees with the model", RunCount{10000}, [](Draw& draw) noexcept {
        std::uint64_t const wide = draw.word();
        std::uint16_t const short_word = draw.integer<std::uint16_t>(0, core::max_of<std::uint16_t>);
        auto const signed_wide = core::bit_cast<std::int64_t>(wide);
        auto const signed_half = core::bit_cast<std::int16_t>(short_word);
        return core::byteswap(opaque(signed_wide)) == core::bit_cast<std::int64_t>(model_byteswap(wide))
            && core::byteswap(opaque(signed_half)) == core::bit_cast<std::int16_t>(model_byteswap(short_word));
    });
}

}  // namespace

int crucible::test::run_properties(Test const& test, PropertyPlan const& plan) {
    test_each_value_of_8_and_16_bits(test, plan);
    test_drawn_values_of_32_and_64_bits(test, plan);
    test_baseline_popcount(test, plan);
    test_wide_shifts(test, plan);
    test_masks_and_signed_byteswap(test, plan);
    return 0;
}
