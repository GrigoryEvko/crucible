// move_lanes_up and scan_max of foundation/Simd.h.  Each lane of each result equals
// the lane that a scalar loop gives, for each count of places below the count of the
// lanes, and for a highest lane at each place.  The lanes are of one, four and eight
// bytes, with and without a sign.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Simd.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Number.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace simd = ::foundation::simd;
namespace fc = ::foundation::core;

// The value comes back through a call that no optimization looks into, so
// each operation below runs on a run-time vector.
template <typename T>
[[nodiscard, gnu::noipa]] T opaque(T value) noexcept {
    return value;
}

// A lane of a mixed pattern, which differs for each place and for each seed.
template <typename T>
[[nodiscard]] constexpr T draw_lane(int place, std::uint64_t seed) noexcept {
    const std::uint64_t word =
        fc::wrapping_mul(seed + fc::wrapping_narrow<std::uint64_t>(place) + 1, std::uint64_t{0x9E3779B97F4A7C15ULL});
    return fc::wrapping_narrow<T>(word >> 29);
}

template <typename T, int Lanes>
[[nodiscard]] simd::vec<T, Lanes> draw_lanes(std::uint64_t seed) noexcept {
    return opaque(
        simd::vec<T, Lanes>([seed](auto lane) noexcept { return draw_lane<T>(decltype(lane)::value, seed); }));
}

template <typename T, int Lanes, int Count>
void check_one_move() {
    const auto value = draw_lanes<T, Lanes>(3);
    const auto below = draw_lanes<T, Lanes>(77);
    const auto moved = simd::move_lanes_up<Count>(value, below);
    for (auto const lane : simd::vec<T, Lanes>::indices()) {
        const int place = fc::wrapping_narrow<int>(lane.raw());
        const T expected = place < Count ? draw_lane<T>(Lanes - Count + place, 77) : draw_lane<T>(place - Count, 3);
        CRUCIBLE_TEST_ASSERT(kTest, moved[lane] == expected);
    }
}

template <typename T, int Lanes>
void check_each_move() {
    [&]<int... Less>(std::integer_sequence<int, Less...>) {
        (check_one_move<T, Lanes, Less + 1>(), ...);
    }(std::make_integer_sequence<int, Lanes - 1>{});
}

template <typename T, int Lanes>
void check_one_scan(simd::vec<T, Lanes> value) {
    const auto scanned = simd::scan_max(value);
    T highest = fc::min_of<T>;
    for (auto const lane : simd::vec<T, Lanes>::indices()) {
        highest = value[lane] > highest ? value[lane] : highest;
        CRUCIBLE_TEST_ASSERT(kTest, scanned[lane] == highest);
    }
}

template <typename T, int Lanes>
void check_scans() {
    for (std::uint64_t seed = 0; seed < 64; ++seed)
        check_one_scan(draw_lanes<T, Lanes>(seed * 1000));
    // The greatest value at one place, and the least value at each other place.
    for (int peak = 0; peak < Lanes; ++peak) {
        const int place = opaque(peak);
        check_one_scan(simd::vec<T, Lanes>(
            [place](auto lane) noexcept { return decltype(lane)::value == place ? fc::max_of<T> : fc::min_of<T>; }));
    }
}

template <typename T, int Lanes>
void check_lane_type() {
    check_each_move<T, Lanes>();
    check_scans<T, Lanes>();
}

}  // namespace

int main() {
    check_lane_type<std::uint32_t, 8>();
    check_lane_type<std::int32_t, 16>();
    check_lane_type<std::uint64_t, 4>();
    check_lane_type<std::int64_t, 8>();
    check_lane_type<std::uint8_t, 32>();
    check_lane_type<std::int8_t, 16>();
    ::fixy::check::pass(kTest, "test_simd_lanes: all tests passed\n");
    return 0;
}
