#pragma once

// Copies of the two pair functions of erf(double) for the sweep of their
// operations (bench/fp_sweep_operations.h): NearForm of erf_near_pair_ and
// RowForm of erf_row_pair_ with erf_row_level_ of fixy/fp/Erf.h.  When an
// operation of Erf.h changes, change its copy in the same way.  The offset of a
// row is exact in each order, so it is no step.

#include <fixy/Core.h>
#include <fixy/fp/Erf.h>

#include "fp_sweep_operations.h"

#include <cstddef>

namespace fp_sweep::operations {

using ::fixy::fp::detail::kErfNearQ;

struct NearForm {
    static constexpr ::fixy::TextView kFile = "fp_sweep_erf_forms.h";
    static constexpr double kSample = 0.05;
    [[nodiscard]] static bool is_input(double input) noexcept { return input < 0.0625; }
    [[nodiscard]] static DoubleWord right_pair(double z) noexcept { return ::fixy::fp::detail::erf_near_pair_(z); }

    template <std::size_t Change>
    [[nodiscard]] static constexpr DoubleWord pair(double z, Steps<Change>& steps) noexcept {
        double const square = z * z;
        steps.variable = "erf_near_pair_: square_low";
        double const square_low = steps.fused(z, z, -square);
        steps.variable = "erf_near_pair_: fourth";
        double const fourth = steps.either(square * square, (square * z) * z);
        steps.variable = "erf_near_pair_: lower";
        double const lower = steps.fused(square, kErfNearQ[5], kErfNearQ[4]);
        steps.variable = "erf_near_pair_: upper";
        double const upper = steps.fused(square, kErfNearQ[7], kErfNearQ[6]);
        steps.variable = "erf_near_pair_: rest";
        double const inner = fma_of_finite(square, upper, kErfNearQ[5]);
        double const rest = steps.either(steps.fused(fourth, upper, lower), fma_of_finite(square, inner, kErfNearQ[4]));
        if (steps.is_harmless()) return DoubleWord{};
        double const first = square * rest;
        steps.variable = "erf_near_pair_: one";
        DoubleWord const one = steps.sum(kErfNearQ[2], square, rest, first);
        steps.variable = "erf_near_pair_: one_low";
        double const first_low = steps.fused(square, rest, -first);
        double const one_low = steps.either(steps.low_sum(one.low, kErfNearQ[3], first_low, square_low * rest),
                                            one.low + (kErfNearQ[3] + fma_of_finite(square_low, rest, first_low)));
        double const second = square * one.high;
        steps.variable = "erf_near_pair_: zero";
        DoubleWord const zero = steps.sum(kErfNearQ[0], square, one.high, second);
        steps.variable = "erf_near_pair_: zero_low";
        double const second_low = steps.fused(square, one.high, -second);
        double const cross = steps.either(steps.fused(square, one_low, square_low * one.high),
                                          fma_of_finite(square_low, one.high, square * one_low));
        double const zero_low = steps.low_sum(zero.low, kErfNearQ[1], second_low, cross);
        steps.variable = "erf_near_pair_: the return";
        double const high = z * zero.high;
        double const high_low = steps.fused(z, zero.high, -high);
        return DoubleWord{high, steps.either(high_low + z * zero_low, fma_of_finite(z, zero_low, high_low))};
    }
};

struct RowForm {
    static constexpr ::fixy::TextView kFile = "fp_sweep_erf_forms.h";
    static constexpr double kSample = 1.3;
    [[nodiscard]] static bool is_input(double input) noexcept { return input >= 0.0625; }
    [[nodiscard]] static DoubleWord right_pair(double z) noexcept { return ::fixy::fp::detail::erf_row_pair_(z); }

    template <std::size_t Change>
    [[nodiscard]] static constexpr DoubleWord level(double high, double low, double t, double inner,
                                                    Steps<Change>& steps) noexcept {
        double const product = t * inner;
        steps.variable = "erf_row_level_: product_low";
        double const product_low = steps.fused(t, inner, -product);
        steps.variable = "erf_row_level_: sum";
        DoubleWord const sum = steps.sum(high, t, inner, product);
        steps.variable = "erf_row_level_: the return";
        double const joined = steps.either(sum.low + (low + product_low), (sum.low + low) + product_low);
        return DoubleWord{sum.high, steps.either(joined, (sum.low + product_low) + low)};
    }

    template <std::size_t Change>
    [[nodiscard]] static constexpr DoubleWord pair(double z, Steps<Change>& steps) noexcept {
        double const t = (z - 0.03125) - 0.0625 * ::fixy::fp::detail::erf_floor_(16.0 * z);
        ::fixy::fp::detail::ErfRow const& row = ::fixy::fp::detail::erf_row_of_(z);
        double const square = t * t;
        double const cube = square * t;
        steps.variable = "erf_row_pair_: fourth";
        double const fourth = steps.either(square * square, cube * t);
        steps.variable = "erf_row_pair_: four_five";
        double const four_five = steps.fused(t, row.terms[9], row.terms[8]);
        steps.variable = "erf_row_pair_: six_seven";
        double const six_seven = steps.fused(t, row.terms[11], row.terms[10]);
        steps.variable = "erf_row_pair_: eight_nine";
        double const eight_nine = steps.fused(t, row.terms[13], row.terms[12]);
        steps.variable = "erf_row_pair_: four_seven";
        double const six_term = fma_of_finite(square, row.terms[10], four_five);
        double const four_seven =
            steps.either(steps.fused(square, six_seven, four_five), fma_of_finite(cube, row.terms[11], six_term));
        steps.variable = "erf_row_pair_: eight_ten";
        double const nine_ten = fma_of_finite(t, row.terms[14], row.terms[13]);
        double const eight_ten =
            steps.either(steps.fused(square, row.terms[14], eight_nine), fma_of_finite(t, nine_ten, row.terms[12]));
        steps.variable = "erf_row_pair_: tail";
        double const six_ten = fma_of_finite(square, eight_ten, six_seven);
        double const tail =
            steps.either(steps.fused(fourth, eight_ten, four_seven), fma_of_finite(square, six_ten, four_five));
        if (steps.is_harmless()) return DoubleWord{};
        // The two levels are calls of one function, so a change is in both.
        std::size_t const first_of_level = steps.next;
        DoubleWord const three = level(row.terms[6], row.terms[7], t, tail, steps);
        steps.next = first_of_level;
        DoubleWord const two = level(row.terms[4], row.terms[5], t, three.high, steps);
        steps.variable = "erf_row_pair_: product_one_low";
        double const product_one = t * two.high;
        double const product_one_low = steps.fused(t, two.high, -product_one);
        steps.variable = "erf_row_pair_: one";
        DoubleWord const one = steps.sum(row.terms[2], t, two.high, product_one);
        steps.variable = "erf_row_pair_: product_zero_low";
        double const product_zero = t * one.high;
        double const product_zero_low = steps.fused(t, one.high, -product_zero);
        steps.variable = "erf_row_pair_: zero";
        DoubleWord const zero = steps.sum(row.terms[0], t, one.high, product_zero);
        steps.variable = "erf_row_pair_: coefficient_lows";
        double const coefficient_lows = steps.fused(t, row.terms[3], row.terms[1]);
        steps.variable = "erf_row_pair_: deep";
        double const deep = steps.either(steps.fused(cube, three.low, coefficient_lows),
                                         fma_of_finite(t, row.terms[3], fma_of_finite(cube, three.low, row.terms[1])));
        steps.variable = "erf_row_pair_: middle";
        double const two_first = fma_of_finite(square, two.low, coefficient_lows);
        double const middle_first =
            steps.either(steps.fused(square, two.low, deep), fma_of_finite(cube, three.low, two_first));
        double const middle =
            steps.either(middle_first + product_zero_low, fma_of_finite(square, two.low, deep + product_zero_low));
        steps.variable = "erf_row_pair_: outer";
        double const outer_fused =
            steps.either(steps.fused(t, one.low, t * product_one_low), fma_of_finite(t, product_one_low, t * one.low));
        double const outer = steps.either(outer_fused, t * (one.low + product_one_low));
        steps.variable = "erf_row_pair_: middle";
        double const joined =
            steps.either(zero.low + (outer + middle), zero.low + ((outer + product_zero_low) + middle_first));
        steps.variable = "erf_row_pair_: the return";
        double const low = steps.either(joined, (zero.low + outer) + middle);
        return DoubleWord{zero.high, steps.either(low, (zero.low + middle) + outer)};
    }
};

}  // namespace fp_sweep::operations
