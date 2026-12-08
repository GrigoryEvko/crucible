// The shifts of foundation/Simd.h: shift_left<S>, shift_right<S>,
// rotate_left<S>, and the shifts with a ShiftCount of mint_shift_count.  Each
// lane of each result equals the scalar shift of the same lane: for the
// constant counts 0, 1, half the width and the width less one, and for each
// count of run time of each lane type.  The mint refuses each count outside
// the width of a lane.  The scalar shift of the oracle has a count below the width, so
// it is defined in C++, and its bits are the same at each ISA level.  The test
// prints the digest of each result, so the runs at each x86 level compare the
// bits of the vector shifts.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Platform.h>
#include <foundation/Simd.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Number.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace simd = ::foundation::simd;
namespace fc = ::foundation::core;

using ::fixy::check::output_digest;
using ::fixy::check::OutputDigest;

// The value comes back through a call that no optimization looks into, so
// each shift below runs on a run-time vector.
template <typename T>
[[nodiscard, gnu::noipa]] T opaque(T value) noexcept {
    return value;
}

// The lanes of one operand: the greatest value, the least value, minus one,
// zero, one, and a mixed pattern.
template <typename T>
[[nodiscard]] constexpr T lane_value(int position) noexcept {
    switch (position % 6) {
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
        default:
            return fc::wrapping_narrow<T>(std::uint64_t{0x9E3779B97F4A7C15ULL});
    }
}

template <typename T, int Lanes>
[[nodiscard]] simd::vec<T, Lanes> operand() noexcept {
    return opaque(simd::vec<T, Lanes>([](auto lane) noexcept { return lane_value<T>(decltype(lane)::value); }));
}

// The scalar shifts of the oracle.  A left shift computes in 64 unsigned bits,
// and the low bits of the lane are its result.  A right shift computes in the
// promoted type of the lane, and its result fits the lane.
template <typename T>
[[nodiscard]] constexpr T scalar_left(T value, int count) noexcept {
    return fc::wrapping_narrow<T>(fc::wrapping_narrow<std::uint64_t>(value) << count);
}

template <typename T>
[[nodiscard]] constexpr T scalar_right(T value, int count) noexcept {
    return fc::wrapping_narrow<T>(value >> count);
}

// The digest of the lanes of a vector, folded into digest.
template <typename T, int Lanes>
[[nodiscard]] std::uint64_t fold_lanes(std::uint64_t digest, simd::vec<T, Lanes> value) noexcept {
    for (auto const lane : simd::vec<T, Lanes>::indices()) {
        digest = (digest ^ fc::wrapping_narrow<std::uint64_t>(value[lane])) * 0x100000001B3ULL;
    }
    return digest;
}

// The constant counts of the lane type: the two shifts, and the rotation of
// an unsigned lane for each count above zero.
template <typename T, int Lanes, int... Counts>
[[nodiscard]] std::uint64_t check_constant_counts(std::uint64_t digest,
                                                  std::integer_sequence<int, Counts...> /*counts*/) noexcept {
    simd::vec<T, Lanes> const value = operand<T, Lanes>();
    auto const check_one = [&]<int Count>() noexcept {
        simd::vec<T, Lanes> const left = simd::shift_left<Count>(value);
        simd::vec<T, Lanes> const right = simd::shift_right<Count>(value);
        for (auto const lane : simd::vec<T, Lanes>::indices()) {
            CRUCIBLE_TEST_ASSERT(kTest, left[lane] == scalar_left(value[lane], Count));
            CRUCIBLE_TEST_ASSERT(kTest, right[lane] == scalar_right(value[lane], Count));
        }
        digest = fold_lanes(fold_lanes(digest, left), right);
        if constexpr (std::is_unsigned_v<T> && Count > 0) {
            simd::vec<T, Lanes> const turned = simd::rotate_left<Count>(value);
            for (auto const lane : simd::vec<T, Lanes>::indices()) {
                T const expected = fc::wrapping_narrow<T>(scalar_left(value[lane], Count)
                                                          | scalar_right(value[lane], simd::lane_bits<T> - Count));
                CRUCIBLE_TEST_ASSERT(kTest, turned[lane] == expected);
            }
            digest = fold_lanes(digest, turned);
        }
    };
    (check_one.template operator()<Counts>(), ...);
    return digest;
}

// Each count of run time: the mint gives a ShiftCount for each count below
// the width and no value for each other count, and each shift with a count
// equals the shift with the constant.
template <typename T, int Lanes>
[[nodiscard]] std::uint64_t check_counts_of_run_time(std::uint64_t digest) noexcept {
    simd::vec<T, Lanes> const value = operand<T, Lanes>();
    int const width = simd::lane_bits<T>;
    for (int count = -2; count <= width + 2; ++count) {
        int const given = opaque(count);
        bool const is_in_range = given >= 0 && given < width;
        CRUCIBLE_TEST_ASSERT(kTest, simd::mint_shift_count<T>(given).is_some() == is_in_range);
        if (!is_in_range) continue;
        simd::ShiftCount<T> const shift =
            simd::mint_shift_count<T>(given).expect("a count below the width of a lane is a shift count");
        CRUCIBLE_TEST_ASSERT(kTest, shift.raw() == given);
        simd::vec<T, Lanes> const left = simd::shift_left(value, shift);
        simd::vec<T, Lanes> const right = simd::shift_right(value, shift);
        for (auto const lane : simd::vec<T, Lanes>::indices()) {
            CRUCIBLE_TEST_ASSERT(kTest, left[lane] == scalar_left(value[lane], given));
            CRUCIBLE_TEST_ASSERT(kTest, right[lane] == scalar_right(value[lane], given));
        }
        digest = fold_lanes(fold_lanes(digest, left), right);
    }
    return digest;
}

template <typename T, int Lanes>
[[nodiscard]] std::uint64_t check_lane_type(std::uint64_t digest) noexcept {
    // The constant counts at the edges and in the middle of the width.  Each
    // count of run time takes the loop of check_counts_of_run_time.
    constexpr int width = simd::lane_bits<T>;
    digest = check_constant_counts<T, Lanes>(digest, std::integer_sequence<int, 0, 1, width / 2, width - 1>{});
    return check_counts_of_run_time<T, Lanes>(digest);
}

// The constant forms are constant expressions too.
static_assert(simd::shift_right<32>(simd::u64x4{std::uint64_t{0xFFFF000000000000ULL}}).raw()[0] == 0xFFFF0000ULL);
static_assert(simd::shift_left<63>(simd::i64x4{std::int64_t{1}}).raw()[0] == fc::min_of<std::int64_t>);
static_assert(simd::rotate_left<1>(simd::u64x4{std::uint64_t{0x8000000000000001ULL}}).raw()[0] == 3ULL);
static_assert(simd::mint_shift_count<std::uint32_t>(31).is_some());
static_assert(simd::mint_shift_count<std::uint32_t>(32).is_none());
static_assert(simd::mint_shift_count<std::int8_t>(-1).is_none());

}  // namespace

int main() {
    std::uint64_t digest = 0xCBF29CE484222325ULL;
    digest = check_lane_type<std::uint64_t, 4>(digest);
    digest = check_lane_type<std::int64_t, 4>(digest);
    digest = check_lane_type<std::uint64_t, 8>(digest);
    digest = check_lane_type<std::int64_t, 8>(digest);
    digest = check_lane_type<std::uint32_t, 8>(digest);
    digest = check_lane_type<std::int32_t, 16>(digest);
    digest = check_lane_type<std::uint16_t, 16>(digest);
    digest = check_lane_type<std::int16_t, 8>(digest);
    digest = check_lane_type<std::uint8_t, 32>(digest);
    digest = check_lane_type<std::int8_t, 16>(digest);
    output_digest(kTest, ::foundation::core::TextView{"shifts of each lane type"}, OutputDigest{digest});
    return 0;
}
