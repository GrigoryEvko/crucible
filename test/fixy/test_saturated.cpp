// Sentinel TU for foundation/core/Saturated.h: the clamped value comes from the
// library and the flag records that clamping happened.
//
// The three checked operations take their clamped value from
// std::saturating_* and compute only the flag.  This TU pins the
// property that delegation has to preserve: the flag is set exactly when
// the exact result does not fit, and the value is then the end of the
// range the exact result ran past.

#include <fixy/Core.h>

#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>

namespace {

using ::fixy::add_sat_checked;
using ::fixy::mul_sat_checked;
using ::fixy::Saturated;
using ::fixy::sub_sat_checked;

static_assert(sizeof(Saturated<std::uint8_t>) == 2);
// The seal refuses a byte image, and the copy constructor stays trivial.
static_assert(!std::is_trivially_copyable_v<Saturated<std::uint64_t>>);
static_assert(std::is_trivially_copy_constructible_v<Saturated<std::uint64_t>>);

// No plain value converts in: exact() states the claim that no clamp made
// the value, at the call.  No caller states the flag, because only the
// checked doors and the two clamped doors build a clamped value.
// Unwrapping drops the observation and stays explicit.
static_assert(!std::is_convertible_v<std::uint64_t, Saturated<std::uint64_t>>);
static_assert(!std::is_constructible_v<Saturated<std::uint64_t>, std::uint64_t>);
static_assert(!std::is_constructible_v<Saturated<std::uint64_t>, std::uint64_t, bool>);
static_assert(!std::is_convertible_v<Saturated<std::uint64_t>, std::uint64_t>);

// The flag takes part in equality: the same number reached two ways is
// two different values.
static_assert(Saturated<int>::exact(5) == Saturated<int>::exact(5));
static_assert(!(Saturated<int>::exact(::foundation::core::max_of<int>) == Saturated<int>::clamped_at_max()));
static_assert(Saturated<std::int8_t>::clamped_at_min().value() == ::foundation::core::min_of<std::int8_t>);

// A later step keeps the flag of an earlier clamp, and a step of a value
// that no clamp made keeps the flag of its own result.
static_assert(Saturated<std::uint8_t>::clamped_at_max().then(Saturated<std::uint8_t>::exact(3)).was_clamped());
static_assert(Saturated<std::uint8_t>::clamped_at_max().then(Saturated<std::uint8_t>::exact(3)).value() == 3);
static_assert(!Saturated<std::uint8_t>::exact(1).then(Saturated<std::uint8_t>::exact(3)).was_clamped());
static_assert(Saturated<std::uint8_t>::exact(1).then(add_sat_checked<std::uint8_t>(250, 10)).was_clamped());

// The flag describes the value that the operation gave.  No accessor
// gives a mutable reference, so a caller cannot change the value and
// keep the flag of a clamp that did not give that value.
template <typename S>
concept WritesValueInPlace = requires(S& carrier) { carrier.value() = typename S::value_type{}; };
static_assert(!WritesValueInPlace<Saturated<std::uint8_t>>);
static_assert(!WritesValueInPlace<Saturated<std::int64_t>>);
static_assert(std::is_same_v<decltype(std::declval<Saturated<std::uint8_t>&>().value()), std::uint8_t const&>);
static_assert(std::is_same_v<decltype(std::declval<Saturated<std::uint8_t>&&>().value()), std::uint8_t>);

// The carrier admits any arithmetic type, but only an integral one has
// checked operations, because the clamp is defined by the integer range.
static_assert(std::is_arithmetic_v<float>);
template <typename T>
concept HasCheckedAdd = requires(T a, T b) { add_sat_checked(a, b); };
static_assert(HasCheckedAdd<std::int32_t>);
static_assert(!HasCheckedAdd<float>, "the clamp is an integer-range notion");
static_assert(!HasCheckedAdd<double>);

// The flag fires exactly when the exact result does not fit, at every
// 8-bit pair.  This is the check the delegation has to survive.
[[nodiscard]] consteval bool add_flag_and_value_agree_exhaustively_u8() noexcept {
    for (unsigned a = 0; a < 256u; ++a) {
        for (unsigned b = 0; b < 256u; ++b) {
            const auto lhs = static_cast<std::uint8_t>(a);
            const auto rhs = static_cast<std::uint8_t>(b);
            const unsigned exact = a + b;
            const bool fits = exact <= 255u;
            const Saturated<std::uint8_t> got = add_sat_checked(lhs, rhs);
            if (got.was_clamped() == fits) return false;
            const auto want = fits ? static_cast<std::uint8_t>(exact) : std::uint8_t{255};
            if (got.value() != want) return false;
        }
    }
    return true;
}
static_assert(add_flag_and_value_agree_exhaustively_u8());

[[nodiscard]] consteval bool sub_flag_and_value_agree_exhaustively_u8() noexcept {
    for (unsigned a = 0; a < 256u; ++a) {
        for (unsigned b = 0; b < 256u; ++b) {
            const auto lhs = static_cast<std::uint8_t>(a);
            const auto rhs = static_cast<std::uint8_t>(b);
            const bool fits = a >= b;
            const Saturated<std::uint8_t> got = sub_sat_checked(lhs, rhs);
            if (got.was_clamped() == fits) return false;
            const auto want = fits ? static_cast<std::uint8_t>(a - b) : std::uint8_t{0};
            if (got.value() != want) return false;
        }
    }
    return true;
}
static_assert(sub_flag_and_value_agree_exhaustively_u8());

// The signed direction is where a hand-written clamp rule would have
// picked the wrong end.  Both ends are exercised.
static_assert(add_sat_checked<std::int8_t>(120, 10).value() == std::numeric_limits<std::int8_t>::max());
static_assert(add_sat_checked<std::int8_t>(120, 10).was_clamped());
static_assert(add_sat_checked<std::int8_t>(-120, -10).value() == std::numeric_limits<std::int8_t>::min());
static_assert(sub_sat_checked<std::int8_t>(-120, 10).value() == std::numeric_limits<std::int8_t>::min());
static_assert(sub_sat_checked<std::int8_t>(120, -10).value() == std::numeric_limits<std::int8_t>::max());
static_assert(mul_sat_checked<std::int8_t>(-16, 16).value() == std::numeric_limits<std::int8_t>::min());
static_assert(mul_sat_checked<std::int8_t>(-16, -16).value() == std::numeric_limits<std::int8_t>::max());
static_assert(mul_sat_checked<std::int8_t>(2, 3).value() == 6);
static_assert(!mul_sat_checked<std::int8_t>(2, 3).was_clamped());

int check_runtime_matches_consteval() {
    volatile std::uint8_t hi = 250;
    volatile std::uint8_t step = 10;
    const auto a = static_cast<std::uint8_t>(hi);
    const auto b = static_cast<std::uint8_t>(step);

    const Saturated<std::uint8_t> sum = add_sat_checked(a, b);
    if (!sum.was_clamped() || sum.value() != 255u) return 10;

    const Saturated<std::uint8_t> diff = sub_sat_checked(b, a);
    if (!diff.was_clamped() || diff.value() != 0u) return 11;

    const Saturated<std::uint8_t> prod = mul_sat_checked(a, b);
    if (!prod.was_clamped() || prod.value() != 255u) return 12;

    const Saturated<std::uint8_t> clean = add_sat_checked(b, b);
    if (clean.was_clamped() || clean.value() != 20u) return 13;

    return 0;
}

// The carrier holds two fields, and every door that fills them has to
// fill both.  The equality above is a constant expression; these are the
// same claims against values the compiler cannot fold.
int check_carrier_shape() {
    using Sat64 = Saturated<std::uint64_t>;

    Sat64 empty{};
    if (empty.value() != 0u || empty.was_clamped()) return 20;

    Sat64 const converted = Sat64::exact(std::uint64_t{777});
    if (converted.value() != 777u || converted.was_clamped()) return 21;

    Sat64 const flagged = Sat64::clamped_at_max();
    if (flagged.value() != ::foundation::core::max_of<std::uint64_t> || !flagged.was_clamped()) return 22;

    const auto add_ok = add_sat_checked<std::uint64_t>(10, 20);
    if (add_ok.value() != 30u || add_ok.was_clamped()) return 23;

    const auto sub_clamped = sub_sat_checked<std::uint64_t>(5, 10);
    if (sub_clamped.value() != 0u || !sub_clamped.was_clamped()) return 24;

    const auto mul_ok = mul_sat_checked<std::uint64_t>(7, 6);
    if (mul_ok.value() != 42u || mul_ok.was_clamped()) return 25;

    // The flag is part of the identity, so two carriers holding the same
    // value but a different flag are not equal.
    if (!(Sat64::exact(std::uint64_t{5}) == Sat64::exact(std::uint64_t{5}))) return 26;
    if (Sat64::exact(::foundation::core::max_of<std::uint64_t>) == Sat64::clamped_at_max()) return 27;

    // The explicit conversion releases the value and drops the flag.
    if (static_cast<std::uint64_t>(Sat64::clamped_at_max()) != ::foundation::core::max_of<std::uint64_t>) return 28;

    const Sat64 src = Sat64::clamped_at_max();
    Sat64 dst;
    dst = src;
    if (dst.value() != src.value() || dst.was_clamped() != src.was_clamped()) return 29;

    // An assignment is the one way to change a carrier, and it replaces
    // the value and the flag together.
    Sat64 carrier = sub_sat_checked<std::uint64_t>(5, 10);
    if (!carrier.was_clamped()) return 30;
    carrier = add_sat_checked<std::uint64_t>(1, 2);
    if (carrier.value() != 3u || carrier.was_clamped()) return 31;

    return 0;
}

// The result of a checked form gives the exact result clamped to the range
// of T, and the flag exactly when the exact result does not fit.
template <class T>
bool clamps_to(Saturated<T> const& result, std::int64_t exact) {
    std::int64_t const lowest = ::foundation::core::min_of<T>;
    std::int64_t const highest = ::foundation::core::max_of<T>;
    bool const fits = exact >= lowest && exact <= highest;
    std::int64_t const clamped = exact < lowest ? lowest : (fits ? exact : highest);
    return std::int64_t{result.value()} == clamped && result.was_clamped() == !fits;
}

// Each pair of bytes of each sign through the three checked forms.  The twin
// of the proof of the check file of Saturated.h
// (test/layer/checks/fixy/Saturated.cpp), which reads each byte against its
// edges at compile time.
template <class T>
int check_each_byte_pair() {
    for (std::int64_t left = ::foundation::core::min_of<T>; left <= ::foundation::core::max_of<T>; ++left) {
        for (std::int64_t right = ::foundation::core::min_of<T>; right <= ::foundation::core::max_of<T>; ++right) {
            auto const first = static_cast<T>(left);
            auto const second = static_cast<T>(right);
            if (!clamps_to(add_sat_checked(first, second), left + right)) return 40;
            if (!clamps_to(sub_sat_checked(first, second), left - right)) return 41;
            if (!clamps_to(mul_sat_checked(first, second), left * right)) return 42;
        }
    }
    return 0;
}

}  // namespace

int main() {
    if (int rc = check_carrier_shape(); rc != 0) return rc;
    if (int rc = check_runtime_matches_consteval(); rc != 0) return rc;
    if (int rc = check_each_byte_pair<std::uint8_t>(); rc != 0) return rc;
    if (int rc = check_each_byte_pair<std::int8_t>(); rc != 0) return rc;

    return 0;
}
