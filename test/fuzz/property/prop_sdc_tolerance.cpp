// ═══════════════════════════════════════════════════════════════════
// prop_sdc_tolerance.cpp — comparison-primitive fuzzer for the silent-
// data-corruption detector (observe/SdcDetect.h, detail:: namespace).
//
// SdcDetector compares redundant cross-Cog compute results to catch
// silent data corruption.  The comparison core is detail::tolerance_equal
// <T> / bitwise_equal<T> / equivalent<T> — templated over every result
// type, with five distinct regimes: signed integral (overflow-safe
// modular abs-diff), unsigned integral, integral-promotion (int8/16),
// floating-point (fabs + uint64→T tolerance cast), and the bitwise
// memcmp fallback.  A false negative here is an undetected corruption;
// a false positive is a spurious Cog quarantine — so the comparison
// must be exactly right across the full input domain.
//
// test_observe_sdc_detect.cpp pins the single most important corner —
// signed tolerance must use true distance, not modular distance
// (test_signed_tolerance_does_not_use_modular_distance) — and a small-
// delta case, both through the SdcDetector class wrapper with a handful
// of hand-picked values.  It never drives the detail comparison directly
// across the domain, never exercises float NaN/inf/±0, never checks
// symmetry or tolerance-monotonicity, and never covers the int8/16
// integer-promotion path or unsigned types.  This fuzzer closes that.
//
// ── Integer runs (8 widths) ──
// The oracle is an independent 128-bit absolute difference — a different
// computation from tolerance_equal's modular `(U)a - (U)b` trick (no
// wraparound; the true magnitude in __int128 space), so a divergence is
// a genuine bug.  Per (a, b, tolerance), corner-biased to {0, ±1, MIN,
// MAX} plus log-uniform random, it asserts:
//   * tolerance_equal == (wide_abs_diff(a,b) <= tolerance)   (oracle)
//   * symmetry: tolerance_equal(a,b,t) == tolerance_equal(b,a,t)
//   * reflexivity: tolerance_equal(a,a,t) for every t (delta 0 ≤ t)
//   * bitwise_equal(a,b) == (a == b)         (integral: bytes ⟺ value)
//   * equivalent() dispatches to the strategy's primitive
//
// ── Float runs (float, double) ──
// No independent oracle (a double reference would diverge from the
// float computation near the boundary), so oracle-free invariants with
// teeth — values decoded from random bits for full NaN/inf/denormal coverage:
//   * symmetry (fabs is sign-symmetric, holds even for NaN operands)
//   * reflexivity for finite a (NaN−NaN and inf−inf are NaN → not equal,
//     so reflexivity is finite-only — pinned explicitly)
//   * NaN operand ⇒ never tolerance-equal
//   * tolerance-monotonicity: equal at t ⇒ equal at UINT64_MAX, and
//     equal at 0 ⇒ equal at t (uint64→T cast is monotone non-decreasing)
//   * equivalent() dispatch
//
// All invariants verified clean by hand-trace before shipping — the
// comparison is correct; this is the full-domain regression net the
// two wrapper-level cases lack.
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <crucible/observe/SdcDetect.h>
#include <fixy/Core.h>

#include <cstdint>
#include <type_traits>

namespace {

namespace det = crucible::observe::detail;
using crucible::observe::SdcComparisonStrategy;
using crucible::fuzz::prop::Draw;

__extension__ using wide_u = unsigned __int128;
__extension__ using wide_s = __int128;

template <typename T>
struct IntSpec {
    T a = 0;
    T b = 0;
    std::uint64_t tolerance = 0;
};

template <typename T>
struct FloatSpec {
    T a = T{0};
    T b = T{0};
    std::uint64_t tolerance = 0;
};

template <typename T>
[[nodiscard]] T gen_int(Draw& draw) noexcept {
    switch (draw.integer<std::uint32_t>(0, 7)) {
        case 0:
            return T{0};
        case 1:
            return T{1};
        case 2:
            return ::fixy::max_of<T>;
        case 3:
            return ::fixy::min_of<T>;
        case 4:
            return static_cast<T>(~T{0});  // all-ones: -1 signed / max unsigned
        default:
            return draw.integer<T>(::fixy::min_of<T>, ::fixy::max_of<T>);
    }
}

[[nodiscard]] std::uint64_t gen_tolerance(Draw& draw) noexcept {
    switch (draw.integer<std::uint32_t>(0, 5)) {
        case 0:
            return 0u;
        case 1:
            return 1u;
        case 2:
            return ::fixy::max_of<std::uint64_t>;
        case 3:
            return draw.integer<std::uint64_t>(0, 15);
        default: {
            const std::uint32_t bits = draw.integer<std::uint32_t>(0, 63);
            return bits == 0u ? 0u : draw.integer<std::uint64_t>(0, (std::uint64_t{1} << bits) - 1u);
        }
    }
}

// Independent wide absolute difference: exact in 128-bit, no modular
// wraparound — a different computation from tolerance_equal's `(U)a-(U)b`.
template <typename T>
[[nodiscard]] wide_u wide_abs_diff(T a, T b) noexcept {
    if constexpr (std::signed_integral<T>) {
        const wide_s wa = a;
        const wide_s wb = b;
        const wide_s diff = wa >= wb ? wa - wb : wb - wa;
        return static_cast<wide_u>(diff);
    } else {
        const wide_u wa = a;
        const wide_u wb = b;
        return wa >= wb ? wa - wb : wb - wa;
    }
}

// The float draw gives its 16 edge values and the finite values.  One draw
// in six takes a raw bit pattern in place, so NaNs of each payload and sign
// come up too.
template <typename T>
[[nodiscard]] T gen_float(Draw& draw) noexcept {
    if (draw.integer<std::uint8_t>(0, 5) != 5) return draw.floating<T>();
    if constexpr (sizeof(T) == 4) {
        return ::fixy::decode<T>(crucible::fuzz::prop::random_word32(draw))
            .expect("each pattern of 32 bits is a value of a float");
    } else {
        return ::fixy::decode<T>(draw.word()).expect("each pattern of 64 bits is a value of a double");
    }
}

template <typename T>
void run_int(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan, ::fixy::TextView const name) {
    crucible::fuzz::prop::holds_on_each(
        test, plan, name, crucible::fuzz::prop::RunCount{1000},
        [](Draw& draw) noexcept -> IntSpec<T> {
            return IntSpec<T>{gen_int<T>(draw), gen_int<T>(draw), gen_tolerance(draw)};
        },
        [](const IntSpec<T>& spec) noexcept -> bool {
            const bool got = det::tolerance_equal<T>(spec.a, spec.b, spec.tolerance);
            const bool want = wide_abs_diff<T>(spec.a, spec.b) <= static_cast<wide_u>(spec.tolerance);
            if (got != want) return false;
            if (det::tolerance_equal<T>(spec.b, spec.a, spec.tolerance) != got) return false;
            if (!det::tolerance_equal<T>(spec.a, spec.a, spec.tolerance)) return false;
            if (det::bitwise_equal<T>(spec.a, spec.b) != (spec.a == spec.b)) return false;
            if (det::equivalent<T>(spec.a, spec.b, SdcComparisonStrategy::ArithmeticTolerance, spec.tolerance) != got) {
                return false;
            }
            if (det::equivalent<T>(spec.a, spec.b, SdcComparisonStrategy::BitwiseEqual, spec.tolerance)
                != det::bitwise_equal<T>(spec.a, spec.b)) {
                return false;
            }
            return true;
        });
}

template <typename T>
void run_float(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan,
               ::fixy::TextView const name) {
    crucible::fuzz::prop::holds_on_each(
        test, plan, name, crucible::fuzz::prop::RunCount{1000},
        [](Draw& draw) noexcept -> FloatSpec<T> {
            return FloatSpec<T>{gen_float<T>(draw), gen_float<T>(draw), gen_tolerance(draw)};
        },
        [](const FloatSpec<T>& spec) noexcept -> bool {
            const T a = spec.a;
            const T b = spec.b;
            const std::uint64_t tol = spec.tolerance;
            const bool got = det::tolerance_equal<T>(a, b, tol);

            // Symmetry — fabs(a−b) == fabs(b−a) even when either is NaN.
            if (det::tolerance_equal<T>(b, a, tol) != got) return false;
            // Reflexivity is finite-only: NaN−NaN and inf−inf are NaN.
            if (::fixy::fp::is_finite(a) && !det::tolerance_equal<T>(a, a, tol)) return false;
            // A NaN operand can never be within tolerance.
            if ((::fixy::fp::is_nan(a) || ::fixy::fp::is_nan(b)) && got) return false;
            // Tolerance-monotonicity: equal at t ⇒ equal at the max tol.
            if (got && !det::tolerance_equal<T>(a, b, ::fixy::max_of<std::uint64_t>)) {
                return false;
            }
            // equal at 0 ⇒ equal at any t (delta==0 ≤ every tolerance).
            if (det::tolerance_equal<T>(a, b, 0u) && !got) return false;
            // equivalent() dispatch.
            if (det::equivalent<T>(a, b, SdcComparisonStrategy::ArithmeticTolerance, tol) != got) {
                return false;
            }
            if (det::equivalent<T>(a, b, SdcComparisonStrategy::BitwiseEqual, tol) != det::bitwise_equal<T>(a, b)) {
                return false;
            }
            return true;
        });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    run_int<std::int8_t>(test, plan, "sdc_tol_i8");
    run_int<std::int16_t>(test, plan, "sdc_tol_i16");
    run_int<std::int32_t>(test, plan, "sdc_tol_i32");
    run_int<std::int64_t>(test, plan, "sdc_tol_i64");
    run_int<std::uint8_t>(test, plan, "sdc_tol_u8");
    run_int<std::uint16_t>(test, plan, "sdc_tol_u16");
    run_int<std::uint32_t>(test, plan, "sdc_tol_u32");
    run_int<std::uint64_t>(test, plan, "sdc_tol_u64");
    run_float<float>(test, plan, "sdc_tol_f32");
    run_float<double>(test, plan, "sdc_tol_f64");
    return 0;
}
