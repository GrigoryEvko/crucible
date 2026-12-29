#pragma once

// Copies of the two pair functions of log(double) for the sweep of their
// operations (bench/fp_sweep_operations.h): LogNearForm of log_near_pair_ and
// LogFastForm of log_pair_ of fixy/fp/Log.h.  log(double) and log_bounded_v1 both
// read these pairs.  When an operation of Log.h changes, change its copy in the
// same way.  The reduction, e ln2_high + l1 and the multiplies by -1/2 are exact
// in each form, so they are no steps.

#include <fixy/Core.h>
#include <fixy/fp/Log.h>

#include "fp_sweep_operations.h"

#include <cstddef>
#include <cstdint>

namespace fp_sweep::operations {

namespace log_detail = ::fixy::fp::detail;

struct LogNearForm {
    static constexpr ::fixy::TextView kFile = "fp_sweep_log_forms.h";
    static constexpr double kSample = 1.001;
    [[nodiscard]] static bool is_input(double input) noexcept {
        return bits_of(input) - log_detail::kLogNearLow < log_detail::kLogNearHigh - log_detail::kLogNearLow;
    }
    [[nodiscard]] static DoubleWord right_pair(double x) noexcept { return log_detail::log_near_pair_(x); }

    template <std::size_t Change>
    [[nodiscard]] static constexpr DoubleWord pair(double x, Steps<Change>& steps) noexcept {
        double const r = x - 1.0;
        double const square = r * r;
        steps.variable = "log_near_pair_: square";
        double const square_low = steps.fused(r, r, -square);
        steps.variable = "log_near_pair_: tail";
        double const four = steps.fused(r, log_detail::kLogB5, log_detail::kLogB4);
        double const three = steps.fused(r, four, log_detail::kLogB3);
        double const two = steps.fused(r, three, log_detail::kLogB2);
        double const estrin_low = fma_of_finite(r, log_detail::kLogB2, log_detail::kLogB1);
        double const estrin_high =
            fma_of_finite(square, log_detail::kLogB5, fma_of_finite(r, log_detail::kLogB4, log_detail::kLogB3));
        double const tail =
            steps.either(steps.fused(r, two, log_detail::kLogB1), fma_of_finite(square, estrin_high, estrin_low));
        steps.variable = "log_near_pair_: curve";
        double const curve = steps.either(steps.either((r * square) * tail, r * (square * tail)), (r * tail) * square);
        if (steps.is_harmless()) return DoubleWord{};
        steps.variable = "log_near_pair_: head";
        double const half = square * -0.5;
        double const high = r + half;
        double const head_low = steps.either(half - (high - r), 0.0);
        steps.variable = "log_near_pair_: the return";
        double const half_low = square_low * -0.5;
        double const low = steps.either(head_low + (half_low + curve), (head_low + half_low) + curve);
        return DoubleWord{high, steps.either(low, (head_low + curve) + half_low)};
    }
};

struct LogFastForm {
    static constexpr ::fixy::TextView kFile = "fp_sweep_log_forms.h";
    static constexpr double kSample = 1.3;
    [[nodiscard]] static bool is_input(double input) noexcept { return !LogNearForm::is_input(input); }
    [[nodiscard]] static DoubleWord right_pair(double x) noexcept {
        return log_detail::log_pair_(log_detail::log_reduce_(bits_of(x)));
    }

    template <std::size_t Change>
    [[nodiscard]] static constexpr DoubleWord pair(double x, Steps<Change>& steps) noexcept {
        log_detail::LogReduction const reduction = log_detail::log_reduce_(bits_of(x));
        log_detail::LogEntry const& entry = log_detail::kLogFirst[reduction.position];
        double const z = reduction.reduced;
        double const square = z * z;
        steps.variable = "log_pair_: fourth";
        double const fourth = steps.either(square * square, (square * z) * z);
        steps.variable = "log_pair_: low_pair";
        double const low_pair = steps.fused(z, log_detail::kLogP3, log_detail::kLogP2);
        steps.variable = "log_pair_: high_part";
        double const inner = steps.fused(z, log_detail::kLogP5, log_detail::kLogP4);
        double const horner = fma_of_finite(z, log_detail::kLogP6, log_detail::kLogP5);
        double const high_part =
            steps.either(steps.fused(square, log_detail::kLogP6, inner), fma_of_finite(z, horner, log_detail::kLogP4));
        steps.variable = "log_pair_: polynomial";
        double const joined = steps.either(steps.fused(fourth, high_part, square * low_pair),
                                           fma_of_finite(square, low_pair, fourth * high_part));
        double const polynomial = steps.either(joined, square * fma_of_finite(square, high_part, low_pair));
        if (steps.is_harmless()) return DoubleWord{};
        steps.variable = "log_pair_: head";
        double const whole = reduction.scale * log_detail::kLogLn2High + entry.high;
        double const high = whole + z;
        double const head_low = steps.either(z - (high - whole), 0.0);
        steps.variable = "log_pair_: rest";
        double const ln2_low = steps.fused(reduction.scale, log_detail::kLogLn2Low, entry.middle);
        steps.variable = "log_pair_: the return";
        double const low = steps.either(polynomial + (head_low + ln2_low), (polynomial + head_low) + ln2_low);
        return DoubleWord{high, steps.either(low, (polynomial + ln2_low) + head_low)};
    }
};

}  // namespace fp_sweep::operations
