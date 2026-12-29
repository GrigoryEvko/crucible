#pragma once

// A copy of exp_bounded_v1 of fixy/fp/ExpBounded.h for the sweep of its
// operations (bench/fp_sweep_operations.h).  The recipe gives one result, so its
// pair is the result and 0.  The bits of version 1 never change, and so this copy
// stays as it is.  Each step has a name, and the inputs of
// test/fixy/fp_exp_witnesses.h name each of them.
//
// Three operations are no steps.  The first step of the reduction is exact.  A
// smaller limit of the tiny path gives the same results, and so does the scale
// of the path past the range for a result in the range.

#include <fixy/Core.h>
#include <fixy/fp/ExpBounded.h>

#include "fp_sweep_operations.h"

#include <cstddef>
#include <cstdint>

namespace fp_sweep::operations {

namespace exp_detail = ::fixy::fp::detail;

struct ExpBoundedForm {
    static constexpr ::fixy::TextView kFile = "fp_sweep_exp_forms.h";
    static constexpr double kSample = 0.5;
    [[nodiscard]] static bool is_input(double /*input*/) noexcept { return true; }
    [[nodiscard]] static DoubleWord right_pair(double x) noexcept {
        return DoubleWord{::fixy::fp::exp_bounded_v1(x), 0.0};
    }

    // The result of a negative k past the range, from s 2^1022.
    template <std::size_t Change>
    [[nodiscard]] static constexpr double past_down(double scale, double sum, Steps<Change>& steps) noexcept {
        steps.variable = "past the range down: two rounds";
        double const result = steps.fused(scale, sum, scale);
        steps.variable = "a subnormal result: low with two rounds";
        double const low_joined = steps.fused(scale, sum, scale - result);
        // Without low, with low joined to the result first, or without rest, the
        // result rounds two times in the same way, so the three have one name.
        steps.variable = "a subnormal result: low or rest left out";
        double const low = steps.either(low_joined, 0.0);
        double const high = 1.0 + result;
        double const rest_joined = steps.either(((1.0 - high) + result) + low, (1.0 - high) + (result + low));
        double const rest = steps.either(rest_joined, 0.0);
        double const rounded = (high + rest) - 1.0;
        steps.variable = "a subnormal result: a bound of 2";
        return steps.either(result < 1.0 ? rounded : result, result < 2.0 ? rounded : result) * 0x1p-1022;
    }

    template <std::size_t Change>
    [[nodiscard]] static constexpr DoubleWord pair(double x, Steps<Change>& steps) noexcept {
        double const magnitude = x < 0.0 ? -x : x;
        if (!(magnitude >= 0x1p-54 && magnitude < 1024.0)) return right_pair(x);
        steps.variable = "rounded: k from one fma, as in exp_pair_";
        double const shifted = steps.either(exp_detail::kExpInvLn2N * x + exp_detail::kExpShift,
                                            fma_of_finite(x, exp_detail::kExpInvLn2N, exp_detail::kExpShift));
        std::uint64_t const shifted_bits = bits_of(shifted);
        double const k = shifted - exp_detail::kExpShift;
        steps.variable = "reduced: the second step with two rounds";
        double const r = steps.fused(k, exp_detail::kExpNegLn2LoN, fma_of_finite(k, exp_detail::kExpNegLn2HiN, x));
        std::uint64_t const index = 2 * (shifted_bits & 127u);
        double const tail = ::fixy::bit_cast<double>(exp_detail::kExpTable[index]);
        std::uint64_t const scale_bits = exp_detail::kExpTable[index + 1] + (shifted_bits << 45);
        double const square = r * r;
        steps.variable = "low_pair: two rounds";
        double const low_pair = steps.fused(r, exp_detail::kExpC3, exp_detail::kExpC2);
        steps.variable = "high_pair: two rounds";
        double const high_pair = steps.fused(r, exp_detail::kExpC5, exp_detail::kExpC4);
        steps.variable = "sum: tau r added to tail";
        double const with_product = steps.either(tail + r, fma_of_finite(tail, r, tail) + r);
        steps.variable = "sum: tail left out";
        double const start = steps.either(with_product, r);
        steps.variable = "sum: the first sum with two rounds";
        double const first_joined = steps.fused(square, low_pair, start);
        steps.variable = "sum: tail after the first sum";
        double const first = steps.either(first_joined, fma_of_finite(square, low_pair, r) + tail);
        steps.variable = "sum: r^4 as (r^2 r) r";
        double const fourth = steps.either(square * square, (square * r) * r);
        steps.variable = "sum: the second sum with two rounds";
        double const second = steps.fused(fourth, high_pair, first);
        steps.variable = "sum: the polynomial joined first, as in exp_pair_";
        double const joined = fma_of_finite(square, high_pair, low_pair);
        double const as_pair = steps.either(second, fma_of_finite(square, joined, start));
        steps.variable = "sum: the polynomial in the form of Horner";
        double const horner = fma_of_finite(r, fma_of_finite(r, high_pair, exp_detail::kExpC3), exp_detail::kExpC2);
        double const sum = steps.either(as_pair, fma_of_finite(square, horner, start));
        double const scale = ::fixy::bit_cast<double>(scale_bits);
        steps.variable = "the last fma: two rounds";
        double const inside = steps.fused(scale, sum, scale);
        double const scale_up = ::fixy::bit_cast<double>(scale_bits - (std::uint64_t{1009} << 52));
        steps.variable = "past the range up: two rounds";
        double const up = steps.fused(scale_up, sum, scale_up) * 0x1p1009;
        double const down = past_down(::fixy::bit_cast<double>(scale_bits + (std::uint64_t{1022} << 52)), sum, steps);
        double const past = (shifted_bits & 0x80000000u) == 0 ? up : down;
        double const result = magnitude < 512.0 ? inside : past;
        steps.variable = "tiny_top: a larger limit";
        double const wide = steps.either(result, magnitude < 0x1p-52 ? 1.0 + x : result);
        return DoubleWord{steps.either(wide, magnitude < 0x1p-27 ? 1.0 + x : result), 0.0};
    }
};

}  // namespace fp_sweep::operations
