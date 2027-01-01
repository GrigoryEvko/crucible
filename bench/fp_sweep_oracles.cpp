// The doors of bench_fp_sweep to the pinned CORE-MATH and the pinned MPFR
// (bench/fp_sweep_oracles.h).  The library core_math_reference of
// bench/CMakeLists.txt holds the six C files of CORE-MATH, and the static
// library of MPFR comes from its configure script, against the pinned GMP.

#include "fp_sweep_oracles.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[core-math-mpfr]: CORE-MATH and MPFR are C libraries, the oracles of the sweep of fixy/fp")

// The state of the random functions of GMP.  mini-gmp.h has no such type, and
// MPFR asks the includer of mpfr.h for this form of it (doc/mini-gmp of the
// source of MPFR).  The doors call no random function.
using gmp_randstate_t = long[1];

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
    mpfr_t argument{};
    mpfr_t exact{};
    mpfr_t difference{};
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
    mpfr_t argument{};
    mpfr_t result{};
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
    mpfr_t argument{};
    mpfr_t exact{};
    mpfr_t sum{};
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
    mpfr_t argument{};
    mpfr_t exact{};
    mpfr_t sum{};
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

namespace {

// A value of MPFR at 256 bits.
class Wide {
public:
    Wide() noexcept { mpfr_init2(value_, 256); }
    ~Wide() { mpfr_clear(value_); }
    Wide(Wide const&) = delete;
    Wide& operator=(Wide const&) = delete;
    [[nodiscard]] mpfr_ptr get() noexcept { return value_; }

private:
    mpfr_t value_{};
};

// value 2^scale modulo 1, rounded to nearest in units of 2^-64, for value >= 0.
// A fraction that rounds up to 1 gives 0.
std::uint64_t fraction_of(mpfr_srcptr value, long scale) noexcept {
    Wide part;
    mpfr_mul_2si(part.get(), value, scale, MPFR_RNDN);
    mpfr_frac(part.get(), part.get(), MPFR_RNDN);
    mpfr_mul_2si(part.get(), part.get(), 64, MPFR_RNDN);
    mpfr_rint(part.get(), part.get(), MPFR_RNDN);
    if (mpfr_cmp_ui_2exp(part.get(), 1, 64) >= 0) return 0;
    return mpfr_get_ui(part.get(), MPFR_RNDN);
}

// 1074 ln2.
void set_offset(mpfr_ptr result) noexcept {
    mpfr_const_log2(result, MPFR_RNDN);
    mpfr_mul_ui(result, result, 1074, MPFR_RNDN);
}

// 2^1074 exp(-(place + 1/2) 2^-43).
void set_input_of_place(mpfr_ptr result, std::uint64_t place) noexcept {
    Wide logarithm;
    mpfr_set_ui(logarithm.get(), place, MPFR_RNDN);
    mpfr_add_d(logarithm.get(), logarithm.get(), 0.5, MPFR_RNDN);
    mpfr_mul_2si(logarithm.get(), logarithm.get(), -43, MPFR_RNDN);
    set_offset(result);
    mpfr_sub(result, result, logarithm.get(), MPFR_RNDN);
    mpfr_exp(result, result, MPFR_RNDN);
}

// 2^43 (1074 ln2 - ln input).
void set_place_of_input(mpfr_ptr result, std::uint64_t input) noexcept {
    Wide logarithm;
    mpfr_log_ui(logarithm.get(), input, MPFR_RNDN);
    set_offset(result);
    mpfr_sub(result, result, logarithm.get(), MPFR_RNDN);
    mpfr_mul_2si(result, result, 43, MPFR_RNDN);
}

}  // namespace

BlockStart start_of_places(std::uint64_t place) noexcept {
    Wide input;
    set_input_of_place(input.get(), place);
    return BlockStart{fraction_of(input.get(), 0), fraction_of(input.get(), -43), fraction_of(input.get(), -87)};
}

BlockStart start_of_inputs(std::uint64_t input) noexcept {
    Wide place;
    Wide inverse;
    Wide square;
    set_place_of_input(place.get(), input);
    mpfr_set_ui(inverse.get(), 1, MPFR_RNDN);
    mpfr_div_ui(inverse.get(), inverse.get(), input, MPFR_RNDN);
    mpfr_sqr(square.get(), inverse.get(), MPFR_RNDN);
    return BlockStart{fraction_of(place.get(), 0), fraction_of(inverse.get(), 43), fraction_of(square.get(), 42)};
}

std::uint64_t input_near_place(std::uint64_t place) noexcept {
    Wide input;
    set_input_of_place(input.get(), place);
    mpfr_rint(input.get(), input.get(), MPFR_RNDN);
    return mpfr_get_ui(input.get(), MPFR_RNDN);
}

Midpoint midpoint_near_input(std::uint64_t input) noexcept {
    Wide place;
    set_place_of_input(place.get(), input);
    std::uint64_t const whole = mpfr_get_ui(place.get(), MPFR_RNDD);
    mpfr_sub_ui(place.get(), place.get(), whole, MPFR_RNDN);
    mpfr_sub_d(place.get(), place.get(), 0.5, MPFR_RNDN);
    mpfr_abs(place.get(), place.get(), MPFR_RNDN);
    return Midpoint{whole, mpfr_get_d(place.get(), MPFR_RNDN)};
}

}  // namespace fp_sweep

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
