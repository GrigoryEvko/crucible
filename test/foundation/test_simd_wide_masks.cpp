// The masks of foundation/Simd.h at 32, 64 and 128 bytes: each comparison, the
// prefix mask, any_of, all_of and none_of, and the sum of the lanes.
//
// A vector that is wider than a register of the target goes through the facade
// one register at a time, so each level of the target takes another path.  Each
// answer must equal the scalar operation on the two lanes, and each lane of a
// mask must hold all ones or zero.  A vector of 128 bytes is wider than each
// register, so the split runs in the build for AVX-512 too.

#include <foundation/Platform.h>
#include <foundation/Simd.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Number.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace {

namespace simd = ::foundation::simd;
namespace fc = ::foundation::core;

// The value comes back through a call that no optimization looks into, so
// each operation below runs on a run-time vector.
template <typename T>
[[nodiscard, gnu::noipa]] T opaque(T value) noexcept {
    return value;
}

constexpr int kValueCount = 8;

// The value of a lane at one position.  The integers hold the two limits of the
// lane, the neighbors of zero, and pairs that differ only in the low half or only in
// the high half of 64 bits.
template <std::integral T>
[[nodiscard]] constexpr T value_at(int position) noexcept {
    switch (position % kValueCount) {
        case 0:
            return fc::max_of<T>;
        case 1:
            return fc::min_of<T>;
        case 2:
            return fc::wrapping_narrow<T>(~std::uint64_t{0});
        case 3:
            return T{0};
        case 4:
            return T{1};
        case 5:
            return fc::wrapping_narrow<T>(std::uint64_t{0x80000000});
        case 6:
            return fc::wrapping_narrow<T>(std::uint64_t{0x100000000});
        default:
            return fc::wrapping_narrow<T>(std::uint64_t{0x100000001});
    }
}

// The floating values hold a NaN, both infinities and both zeros.
template <std::floating_point T>
[[nodiscard]] constexpr T value_at(int position) noexcept {
    switch (position % kValueCount) {
        case 0:
            return fc::infinity_of<T>;
        case 1:
            return -fc::infinity_of<T>;
        case 2:
            return fc::quiet_nan_of<T>;
        case 3:
            return -T{0};
        case 4:
            return T{0};
        case 5:
            return T{1};
        case 6:
            return T{-1};
        default:
            return T{1.5f};
    }
}

enum class Question : std::uint8_t {
    equal,
    not_equal,
    less,
    less_equal,
    greater,
    greater_equal,
};

// The scalar answer.  Two values are equal when neither one is less, and a NaN is
// equal to no value.
template <typename T>
[[nodiscard]] bool answer_scalar(Question question, T left, T right) noexcept {
    switch (question) {
        case Question::equal:
            return left <= right && left >= right;
        case Question::not_equal:
            return !(left <= right && left >= right);
        case Question::less:
            return left < right;
        case Question::less_equal:
            return left <= right;
        case Question::greater:
            return left > right;
        case Question::greater_equal:
            return left >= right;
        default:
            fc::unreachable();
    }
}

// Each lane of the mask holds all ones where the scalar answer is true, and zero in
// each other lane.
template <typename MaskElement, int Lanes>
[[gnu::noinline]] void check_mask(simd::mask<MaskElement, Lanes> mask,
                                  fc::FixedArray<bool, static_cast<std::size_t>(Lanes)> const& answers) {
    using Bits = simd::vec<MaskElement, Lanes>;
    const Bits bits = simd::select<MaskElement, Lanes>(mask, Bits{MaskElement{-1}}, Bits{MaskElement{0}});
    for (auto const lane : Bits::indices()) {
        const MaskElement expected = answers.at(lane) ? MaskElement{-1} : MaskElement{0};
        CRUCIBLE_FATAL_INVARIANT(mask[lane] == answers.at(lane) && bits[lane] == expected);
    }
}

// The vector whose lane holds the value of the position lane + shift.
template <typename V>
[[nodiscard, gnu::noipa]] V load_values(int shift) noexcept {
    fc::FixedArray<typename V::value_type, V::size()> values{};
    for (auto const lane : V::indices())
        values.set(lane, value_at<typename V::value_type>(fc::wrapping_narrow<int>(lane.raw()) + shift));
    return simd::load<V>(values.view());
}

// Each comparison on each pair of the values, against the scalar comparison.
// The right operand of a lane is the value of position lane + shift.
template <typename T, int Lanes>
void check_comparisons(int shift) {
    using V = simd::vec<T, Lanes>;
    const V left = load_values<V>(0);
    const V right = load_values<V>(shift);
    const auto check = [shift](Question question, typename V::mask_type mask) {
        fc::FixedArray<bool, V::size()> answers{};
        for (auto const lane : V::indices()) {
            const int position = fc::wrapping_narrow<int>(lane.raw());
            answers.set(lane, answer_scalar(question, value_at<T>(position), value_at<T>(position + shift)));
        }
        check_mask(mask, answers);
    };
    check(Question::equal, left == right);
    check(Question::not_equal, left != right);
    check(Question::less, left < right);
    check(Question::less_equal, left <= right);
    check(Question::greater, left > right);
    check(Question::greater_equal, left >= right);
}

// The number of a lane, or a count of lanes, as a value of the lane type.
template <typename T>
[[nodiscard]] constexpr T lane_number(int number) noexcept {
    if constexpr (std::integral<T>) {
        return fc::wrapping_narrow<T>(number);
    } else {
        return static_cast<T>(number);
    }
}

// The prefix mask of one count: a lane is set when its number is less than the
// count, both as values of the lane type.
template <typename T, int Lanes>
void check_prefix(int count) {
    using V = simd::vec<T, Lanes>;
    fc::FixedArray<bool, V::size()> answers{};
    for (auto const lane : V::indices())
        answers.set(lane, lane_number<T>(fc::wrapping_narrow<int>(lane.raw())) < lane_number<T>(count));
    check_mask(simd::prefix_mask<V>(opaque(count)), answers);
}

// The three questions about a mask, for a mask with one lane set, with one lane
// clear, with each lane set and with no lane set.
template <typename T, int Lanes>
void check_questions() {
    using V = simd::vec<T, Lanes>;
    const V numbers = opaque(simd::iota_v<V>());
    for (int lane = 0; lane < Lanes; ++lane) {
        const V one(lane_number<T>(opaque(lane)));
        const auto only = numbers == one;
        const auto others = numbers != one;
        CRUCIBLE_FATAL_INVARIANT(simd::any_of(only) && !simd::all_of(only) && !simd::none_of(only));
        CRUCIBLE_FATAL_INVARIANT(simd::any_of(others) && !simd::all_of(others) && !simd::none_of(others));
    }
    const auto each = numbers == opaque(numbers);
    const auto none = numbers != opaque(numbers);
    CRUCIBLE_FATAL_INVARIANT(simd::any_of(each) && simd::all_of(each) && !simd::none_of(each));
    CRUCIBLE_FATAL_INVARIANT(!simd::any_of(none) && !simd::all_of(none) && simd::none_of(none));
}

// The sum of lanes that all differ, against the scalar sum modulo two to the width
// of the lane.
template <std::integral T, int Lanes>
void check_sum() {
    using V = simd::vec<T, Lanes>;
    const auto term = [](int lane) noexcept {
        return (fc::wrapping_narrow<std::uint64_t>(lane) + 1) * 0x9E3779B97F4A7C15ULL >> 7;
    };
    fc::FixedArray<T, V::size()> values{};
    std::uint64_t sum = 0;
    for (auto const lane : V::indices()) {
        const std::uint64_t value = term(fc::wrapping_narrow<int>(lane.raw()));
        values.set(lane, fc::wrapping_narrow<T>(value));
        sum += value;
    }
    CRUCIBLE_FATAL_INVARIANT(simd::reduce_add(opaque(simd::load<V>(values.view()))) == fc::wrapping_narrow<T>(sum));
}

template <typename T, std::size_t Bytes>
void check_width() {
    constexpr int lanes = static_cast<int>(Bytes / sizeof(T));
    for (int shift = 0; shift < kValueCount; ++shift)
        check_comparisons<T, lanes>(shift);
    for (int count = -2; count <= lanes + 2; ++count)
        check_prefix<T, lanes>(count);
    check_prefix<T, lanes>(fc::max_of<int>);
    check_prefix<T, lanes>(fc::min_of<int>);
    check_questions<T, lanes>();
    if constexpr (std::integral<T>) check_sum<T, lanes>();
}

template <typename T>
void check_lane_type() {
    check_width<T, 32>();
    check_width<T, 64>();
    check_width<T, 128>();
}

// The same answers in a constant evaluation.
using Wide = simd::vec<std::int64_t, 16>;
constexpr Wide wide_numbers = simd::iota_v<Wide>();
static_assert((wide_numbers < Wide{9})[fc::index<8>()]);
static_assert(!(wide_numbers < Wide{9})[fc::index<9>()]);
static_assert(simd::any_of(wide_numbers == Wide{15}) && !simd::all_of(wide_numbers == Wide{15}));
static_assert(simd::all_of(wide_numbers >= Wide{0}) && simd::none_of(wide_numbers > Wide{15}));

}  // namespace

int main() {
    check_lane_type<std::int8_t>();
    check_lane_type<std::int32_t>();
    check_lane_type<std::uint32_t>();
    check_lane_type<std::int64_t>();
    check_lane_type<std::uint64_t>();
    check_lane_type<float>();
    check_lane_type<double>();
    return 0;
}
