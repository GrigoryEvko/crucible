// The doors of bench_fp_sweep to the pinned CORE-MATH and the pinned MPFR
// (bench/fp_sweep_oracles.h).  The library core_math_reference of
// bench/CMakeLists.txt holds the six C files of CORE-MATH, and the static
// library of MPFR comes from its configure script, against the pinned GMP.

#include "fp_sweep_oracles.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[core-math-mpfr]: CORE-MATH and MPFR are C libraries, the oracles of the sweep of fixy/fp")

#include <mpfr.h>

extern "C" {
float cr_expf(float);
float cr_logf(float);
float cr_erff(float);
double cr_exp(double);
double cr_log(double);
double cr_erf(double);
}

namespace fp_sweep {

float correctly_rounded(Function function, float input) noexcept {
    switch (function) {
        case Function::Exp:
            return cr_expf(input);
        case Function::Log:
            return cr_logf(input);
        case Function::Erf:
            return cr_erff(input);
        default:
            ::fixy::unreachable();
    }
}

double correctly_rounded(Function function, double input) noexcept {
    switch (function) {
        case Function::Exp:
            return cr_exp(input);
        case Function::Log:
            return cr_log(input);
        case Function::Erf:
            return cr_erf(input);
        default:
            ::fixy::unreachable();
    }
}

double error_in_ulp(Function function, ::fixy::Side<side::Input, double> input,
                    ::fixy::Side<side::Result, double> result) noexcept {
    // The precision of the exact value: 200 bits hold the result of a double
    // input far past the error that the sweep measures.
    mpfr_t argument;
    mpfr_t exact;
    mpfr_t difference;
    mpfr_init2(argument, 53);
    mpfr_init2(exact, 200);
    mpfr_init2(difference, 200);
    mpfr_set_d(argument, input.value(), MPFR_RNDN);
    switch (function) {
        case Function::Exp:
            mpfr_exp(exact, argument, MPFR_RNDN);
            break;
        case Function::Log:
            mpfr_log(exact, argument, MPFR_RNDN);
            break;
        case Function::Erf:
            mpfr_erf(exact, argument, MPFR_RNDN);
            break;
        default:
            ::fixy::unreachable();
    }
    double error = 0.0;
    if (mpfr_zero_p(exact) == 0) {
        mpfr_sub_d(difference, exact, result.value(), MPFR_RNDN);
        long last_place = mpfr_get_exp(exact) - 53;
        if (last_place < -1074) last_place = -1074;
        mpfr_mul_2si(difference, difference, -last_place, MPFR_RNDN);
        error = mpfr_get_d(difference, MPFR_RNDN);
    } else if (__builtin_bit_cast(std::uint64_t, result.value()) << 1 != 0) {
        error = ::fixy::infinity_of<double>;
    }
    mpfr_clear(argument);
    mpfr_clear(exact);
    mpfr_clear(difference);
    return error < 0.0 ? -error : error;
}

namespace {

// f(x) of MPFR into result, rounded to nearest at the precision of result.
// Returns the ternary value of MPFR.
int apply(Function function, mpfr_t result, mpfr_t argument) noexcept {
    switch (function) {
        case Function::Exp:
            return mpfr_exp(result, argument, MPFR_RNDN);
        case Function::Log:
            return mpfr_log(result, argument, MPFR_RNDN);
        case Function::Erf:
            return mpfr_erf(result, argument, MPFR_RNDN);
        default:
            ::fixy::unreachable();
    }
}

}  // namespace

double rounded_by_mpfr(Function function, ::fixy::Side<side::Input, double> input) noexcept {
    // The exponent range of a double: 2^-1074 = 0.5 * 2^-1073 is the smallest
    // value, and the largest finite value is below 2^1024.
    mpfr_exp_t const old_least = mpfr_get_emin();
    mpfr_exp_t const old_most = mpfr_get_emax();
    mpfr_set_emin(-1073);
    mpfr_set_emax(1024);
    mpfr_t argument;
    mpfr_t result;
    mpfr_init2(argument, 53);
    mpfr_init2(result, 53);
    mpfr_set_d(argument, input.value(), MPFR_RNDN);
    int const ternary = apply(function, result, argument);
    mpfr_subnormalize(result, ternary, MPFR_RNDN);
    double const value = mpfr_get_d(result, MPFR_RNDN);
    mpfr_clear(argument);
    mpfr_clear(result);
    mpfr_set_emin(old_least);
    mpfr_set_emax(old_most);
    return value;
}

double error_of_pair(Function function, ::fixy::Side<side::Input, double> input, Pair pair) noexcept {
    mpfr_t argument;
    mpfr_t exact;
    mpfr_t sum;
    mpfr_init2(argument, 53);
    mpfr_init2(exact, 300);
    mpfr_init2(sum, 300);
    mpfr_set_d(argument, input.value(), MPFR_RNDN);
    static_cast<void>(apply(function, exact, argument));
    mpfr_set_d(sum, pair.high, MPFR_RNDN);
    mpfr_add_d(sum, sum, pair.low, MPFR_RNDN);
    mpfr_sub(sum, sum, exact, MPFR_RNDN);
    mpfr_div(sum, sum, exact, MPFR_RNDN);
    double const error = mpfr_get_d(sum, MPFR_RNDN);
    mpfr_clear(argument);
    mpfr_clear(exact);
    mpfr_clear(sum);
    return error < 0.0 ? -error : error;
}

double error_of_triple(Function function, ::fixy::Side<side::Input, double> input, Triple triple) noexcept {
    // 400 bits hold the sum of three doubles exactly, and f(x) far past the
    // error 2^-137 that the sweep measures.
    mpfr_t argument;
    mpfr_t exact;
    mpfr_t sum;
    mpfr_init2(argument, 53);
    mpfr_init2(exact, 400);
    mpfr_init2(sum, 400);
    mpfr_set_d(argument, input.value(), MPFR_RNDN);
    static_cast<void>(apply(function, exact, argument));
    mpfr_set_d(sum, triple.high, MPFR_RNDN);
    mpfr_add_d(sum, sum, triple.middle, MPFR_RNDN);
    mpfr_add_d(sum, sum, triple.low, MPFR_RNDN);
    mpfr_sub(sum, sum, exact, MPFR_RNDN);
    mpfr_div(sum, sum, exact, MPFR_RNDN);
    double const error = mpfr_get_d(sum, MPFR_RNDN);
    mpfr_clear(argument);
    mpfr_clear(exact);
    mpfr_clear(sum);
    return error < 0.0 ? -error : error;
}

}  // namespace fp_sweep

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
