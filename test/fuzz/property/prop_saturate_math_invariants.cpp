// ═══════════════════════════════════════════════════════════════════
// prop_saturate_math_invariants — saturating_add, saturating_sub and
// saturating_mul of foundation/core/Arithmetic.h: mathematical properties
// under random stress.
//
// Each form gives the exact result when no overflow occurs.  On overflow
// it gives the nearest limit of the type.  This test compares the two
// paths with a reference from the overflow builtins.
//
// ─── Bug classes this catches ──────────────────────────────────────
//
// 1. Miscompilation of __builtin_{add,sub,mul}_overflow on a target
//    microarchitecture (Zen 4, Sapphire Rapids, Graviton3).  Property
//    tests with fresh random (a, b) pairs each iteration exercise the
//    overflow-check paths the compiler autogenerates; a codegen
//    regression that drops the carry flag check surfaces immediately
//    as a mismatch against the naïve `a + b` reference on non-overflow
//    inputs, or as a non-MAX result on overflow inputs.
//
// 2. Sign-direction bug in signed saturation.  The clamp must pick
//    MIN or MAX from the sign of the exact result.  A clamp that gives
//    MAX for add_sat(MAX, 1) and also for add_sat(MIN, -1) is wrong.
//    The fuzzer covers both halves.
//
// 3. Saturation direction confusion for mul_sat.  Sign of the
//    mathematical product is neg iff exactly one operand is negative.
//    Getting the boolean wrong (AND instead of XOR) passes most tests
//    but fails on (negative, positive) overflow and (negative,
//    negative) overflow — both reached by random sampling at scale.
//
// 4. Silent wrap on the overflow path.  If a future refactor drops
//    the `if (__builtin_*_overflow)` guard and just returns `r`, the
//    wrap result coincides with naïve math modulo 2^N — only the
//    saturation-specific assertions in this file catch that.
//
// 5. Commutativity violations from lazy short-circuit ordering (e.g.,
//    always checking `a < 0` before `b < 0` produces the right
//    answer for `mul_sat(a, b)` but could differ from `mul_sat(b, a)`
//    if a subtle branch evaluates operands asymmetrically).
//
// 6. Unsigned sub_sat wrapping to UINT_MAX instead of clamping to 0.
//    Standard-library implementations have historically gotten this
//    wrong.  The clamp must give 0 for an unsigned type, and this
//    test holds that.
//
// ─── Strategy ──────────────────────────────────────────────────────
//
// Each iteration picks a random (a, b) pair drawn from a mixed
// distribution:
//   - 40% small values (|x| < 2^16) to exercise the no-overflow path
//   - 30% medium values (2^32-scale) to mix overflow frequency
//   - 30% pathological (near MIN/MAX) to force saturation
//
// The properties are checked for both uint64_t and int64_t to cover
// the signed/unsigned code paths independently.  A parallel
// uint32_t / int32_t pair verifies the template works for narrower
// types too.
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <foundation/Quarantine.h>
#include <foundation/core/Arithmetic.h>

#include <cstdint>

namespace {

// ─── Reference arithmetic via builtins ────────────────────────────
//
// The naïve "truth" we differentiate against.  Returns the overflow
// flag alongside the (wrapped) result — the fuzzer uses the flag to
// decide which branch of sat_* the saturating function should follow.
template <typename T>
struct RefResult {
    T const value;
    bool const overflowed;
};

// The overflow builtins of GCC are the reference.  They stand apart from
// the saturating forms of the base that the test checks.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[overflow-builtins-gcc]: the overflow builtins of GCC are the model of the saturating operations")
template <typename T>
[[nodiscard]] constexpr RefResult<T> ref_add(T a, T b) noexcept {
    T r{};
    const bool ov = __builtin_add_overflow(a, b, &r);
    return {r, ov};
}

template <typename T>
[[nodiscard]] constexpr RefResult<T> ref_sub(T a, T b) noexcept {
    T r{};
    const bool ov = __builtin_sub_overflow(a, b, &r);
    return {r, ov};
}

template <typename T>
[[nodiscard]] constexpr RefResult<T> ref_mul(T a, T b) noexcept {
    T r{};
    const bool ov = __builtin_mul_overflow(a, b, &r);
    return {r, ov};
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// ─── Saturation sentinel selectors ────────────────────────────────
//
// For add/sub: overflow direction depends on sign of `a` for signed
// types, always MAX for unsigned add, always 0 for unsigned sub.
// For mul: overflow direction depends on XOR of signs (signed only).

template <typename T>
[[nodiscard]] constexpr T expected_add_sat_overflow(T a, T /*b*/) noexcept {
    if constexpr (std::is_signed_v<T>) {
        return (a < T{0}) ? ::fixy::min_of<T> : ::fixy::max_of<T>;
    } else {
        return ::fixy::max_of<T>;
    }
}

template <typename T>
[[nodiscard]] constexpr T expected_sub_sat_overflow(T a, T /*b*/) noexcept {
    if constexpr (std::is_signed_v<T>) {
        return (a < T{0}) ? ::fixy::min_of<T> : ::fixy::max_of<T>;
    } else {
        return ::fixy::min_of<T>;  // = 0 for unsigned
    }
}

template <typename T>
[[nodiscard]] constexpr T expected_mul_sat_overflow(T a, T b) noexcept {
    if constexpr (std::is_signed_v<T>) {
        const bool neg = (a < T{0}) != (b < T{0});
        return neg ? ::fixy::min_of<T> : ::fixy::max_of<T>;
    } else {
        return ::fixy::max_of<T>;
    }
}

// ─── Operand generator ────────────────────────────────────────────
//
// Mixed distribution: small / medium / pathological.  Works for both
// signed and unsigned T via static branching on signedness.

template <typename T>
[[nodiscard]] T random_operand(crucible::fuzz::prop::Draw& draw) noexcept {
    const uint32_t bucket = draw.integer<std::uint32_t>(0, 99);
    const uint64_t bits = draw.word();

    if (bucket < 40) {
        // Small: fits in 16 bits.
        const auto small = static_cast<uint16_t>(bits & 0xFFFFu);
        if constexpr (std::is_signed_v<T>) {
            // Map to signed range including negatives.
            return static_cast<T>(static_cast<int32_t>(small) - 0x8000);
        } else {
            return static_cast<T>(small);
        }
    }
    if (bucket < 70) {
        // Medium: up to 32 bits.
        const auto med = static_cast<uint32_t>(bits & 0xFFFFFFFFu);
        if constexpr (std::is_signed_v<T>) {
            return static_cast<T>(static_cast<int32_t>(med));
        } else {
            return static_cast<T>(med);
        }
    }
    // Pathological: full-width, frequently near MIN/MAX.
    if constexpr (sizeof(T) == 8) {
        return static_cast<T>(bits);
    } else {
        return static_cast<T>(bits & 0xFFFFFFFFu);
    }
}

// ─── Property checks (one instantiation per type) ─────────────────
//
// Returns true if all invariants hold for the given (a, b).  A single
// false propagates up and triggers report_failure in the runner.

template <typename T>
[[nodiscard]] bool check_sat_props(T a, T b) noexcept {
    using ::foundation::core::saturating_add;
    using ::foundation::core::saturating_mul;
    using ::foundation::core::saturating_sub;
    constexpr T kZero = T{0};
    constexpr T kOne = T{1};
    constexpr T kMin = ::fixy::min_of<T>;
    constexpr T kMax = ::fixy::max_of<T>;

    // ── Algebraic identities (additive / multiplicative neutral) ──
    if (saturating_add<T>(a, kZero) != a) return false;
    if (saturating_add<T>(kZero, a) != a) return false;
    if (saturating_sub<T>(a, kZero) != a) return false;
    if (saturating_sub<T>(a, a) != kZero) return false;
    if (saturating_mul<T>(a, kOne) != a) return false;
    if (saturating_mul<T>(kOne, a) != a) return false;
    if (saturating_mul<T>(a, kZero) != kZero) return false;
    if (saturating_mul<T>(kZero, a) != kZero) return false;

    // ── Commutativity ────────────────────────────────────────────
    if (saturating_add<T>(a, b) != saturating_add<T>(b, a)) return false;
    if (saturating_mul<T>(a, b) != saturating_mul<T>(b, a)) return false;

    // ── Differential vs reference: add ───────────────────────────
    {
        const RefResult<T> ref = ref_add<T>(a, b);
        const T got = saturating_add<T>(a, b);
        if (!ref.overflowed) {
            if (got != ref.value) return false;
        } else {
            if (got != expected_add_sat_overflow<T>(a, b)) return false;
        }
    }

    // ── Differential vs reference: sub ───────────────────────────
    {
        const RefResult<T> ref = ref_sub<T>(a, b);
        const T got = saturating_sub<T>(a, b);
        if (!ref.overflowed) {
            if (got != ref.value) return false;
        } else {
            if (got != expected_sub_sat_overflow<T>(a, b)) return false;
        }
    }

    // ── Differential vs reference: mul ───────────────────────────
    {
        const RefResult<T> ref = ref_mul<T>(a, b);
        const T got = saturating_mul<T>(a, b);
        if (!ref.overflowed) {
            if (got != ref.value) return false;
        } else {
            if (got != expected_mul_sat_overflow<T>(a, b)) return false;
        }
    }

    // ── Saturation at extremes ───────────────────────────────────
    //
    // These are true for ALL T and ALL (a, b) regardless of the
    // random draw — we hard-code the extreme operands each iteration
    // to guarantee the saturation path is taken every time (random
    // draws alone leave it probabilistic).
    if constexpr (std::is_unsigned_v<T>) {
        // Unsigned add: MAX + anything positive → MAX.
        if (a != kZero) {
            if (saturating_add<T>(kMax, a) != kMax) return false;
            if (saturating_add<T>(a, kMax) != kMax) return false;
        }
        // Unsigned sub: 0 - anything positive → 0.
        if (a != kZero) {
            if (saturating_sub<T>(kZero, a) != kZero) return false;
        }
        // Unsigned mul: MAX * k (k>1) → MAX; MAX * 0 → 0; MAX * 1 → MAX.
        if (a > kOne) {
            if (saturating_mul<T>(kMax, a) != kMax) return false;
            if (saturating_mul<T>(a, kMax) != kMax) return false;
        }
        if (saturating_mul<T>(kMax, kZero) != kZero) return false;
        if (saturating_mul<T>(kMax, kOne) != kMax) return false;
    } else {
        // Signed add: MAX + positive → MAX; MIN + negative → MIN.
        if (a > kZero) {
            if (saturating_add<T>(kMax, a) != kMax) return false;
            if (saturating_add<T>(a, kMax) != kMax) return false;
        }
        if (a < kZero) {
            if (saturating_add<T>(kMin, a) != kMin) return false;
            if (saturating_add<T>(a, kMin) != kMin) return false;
        }
        // Signed sub: MAX - negative → MAX; MIN - positive → MIN.
        if (a < kZero && a != kMin) {
            if (saturating_sub<T>(kMax, a) != kMax) return false;
        }
        if (a > kZero) {
            if (saturating_sub<T>(kMin, a) != kMin) return false;
        }
        // Signed mul extreme: MIN * (-1) overflows (|MIN| > MAX) → MAX.
        if (kMin != T{0}) {
            if (saturating_mul<T>(kMin, T{-1}) != kMax) return false;
        }
    }

    return true;
}

// ─── Generated input wrapper ──────────────────────────────────────
//
// Holds (a, b) for each type we exercise.  One draw per iteration
// provides coverage for four distinct instantiations.

struct Input {
    uint64_t u64_a = 0, u64_b = 0;
    int64_t i64_a = 0, i64_b = 0;
    uint32_t u32_a = 0, u32_b = 0;
    int32_t i32_a = 0, i32_b = 0;
};

[[nodiscard]] Input generate(crucible::fuzz::prop::Draw& draw) noexcept {
    Input in{};
    in.u64_a = random_operand<uint64_t>(draw);
    in.u64_b = random_operand<uint64_t>(draw);
    in.i64_a = random_operand<int64_t>(draw);
    in.i64_b = random_operand<int64_t>(draw);
    in.u32_a = random_operand<uint32_t>(draw);
    in.u32_b = random_operand<uint32_t>(draw);
    in.i32_a = random_operand<int32_t>(draw);
    in.i32_b = random_operand<int32_t>(draw);
    return in;
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible::fuzz::prop;

    holds_on_each(
        test, plan, "saturate math invariants (u64/i64/u32/i32)", RunCount{1000},
        [](Draw& draw) noexcept { return generate(draw); },
        [](const Input& in) {
            // The run-time read defeats constexpr folding of the
            // constexpr saturating forms.  Each iteration's (a, b)
            // must enter saturating_add / _sub / _mul at RUNTIME so
            // the __builtin_*_overflow codegen is actually exercised
            // rather than constant-folded away.  Each check reads the
            // input again, as a read through a volatile pointer does.
            if (!check_sat_props<uint64_t>(read_at_run_time(in).u64_a, read_at_run_time(in).u64_b)) return false;
            if (!check_sat_props<int64_t>(read_at_run_time(in).i64_a, read_at_run_time(in).i64_b)) return false;
            if (!check_sat_props<uint32_t>(read_at_run_time(in).u32_a, read_at_run_time(in).u32_b)) return false;
            if (!check_sat_props<int32_t>(read_at_run_time(in).i32_a, read_at_run_time(in).i32_b)) return false;
            return true;
        });
    return 0;
}
