#pragma once

// The doors of bench_fp_sweep to its two oracles, the pins of utils/pins.txt:
//
//   correctly_rounded(function, x)   the correctly rounded result of the
//                                    pinned CORE-MATH, for a float and a
//                                    double
//   error_in_ulp(function, x, y)     |f(x) - y| in units of the last place of
//                                    a double at f(x), with f(x) of MPFR at
//                                    200 bits.  A subnormal f(x) has the last
//                                    place 2^-1074
//   rounded_by_mpfr(function, x)     the correctly rounded result of MPFR, at
//                                    the precision of a double, with the
//                                    subnormal range and the overflow of a
//                                    double
//   error_of_pair(function, x, p)    |p.high + p.low - f(x)| / f(x), with f(x)
//                                    and the sum at 300 bits
//   error_of_triple(function, x, t)  |t.high + t.middle + t.low - f(x)| /
//                                    f(x), with f(x) and the sum at 400 bits
//   start_of_places, start_of_inputs, input_near_place, midpoint_near_input
//                                    the values of MPFR at 256 bits for the walk
//                                    of bench/fp_sweep_midpoints.h
//
// bench/fp_sweep_oracles.cpp holds the doors in a region of the C ABI of the
// two libraries.  Only the preset bench builds them (CRUCIBLE_FP_SWEEP), and
// the product links none of their code.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstdint>

namespace fp_sweep {

// The function of a sweep.
enum class Function : std::uint8_t {
    Exp,
    Log,
    Erf,
};

namespace side {

// The input of a function, and the result of the function under test.
struct Input final {};
struct Result final {};

}  // namespace side

[[nodiscard]] float correctly_rounded(Function function, float input) noexcept;
[[nodiscard]] double correctly_rounded(Function function, double input) noexcept;

[[nodiscard]] double error_in_ulp(Function function, ::fixy::Side<side::Input, double> input,
                                  ::fixy::Side<side::Result, double> result) noexcept;

[[nodiscard]] double rounded_by_mpfr(Function function, ::fixy::Side<side::Input, double> input) noexcept;

// A value as the unevaluated sum high + low of two doubles.
struct Pair {
    double high = 0.0;
    double low = 0.0;
};

[[nodiscard]] double error_of_pair(Function function, ::fixy::Side<side::Input, double> input, Pair pair) noexcept;

// A value as the unevaluated sum high + middle + low of three doubles.
struct Triple {
    double high = 0.0;
    double middle = 0.0;
    double low = 0.0;
};

[[nodiscard]] double error_of_triple(Function function, ::fixy::Side<side::Input, double> input,
                                     Triple triple) noexcept;

// The start of a block of the walk of the midpoints: the value at j = 0, and the
// factors of j and of j^2.  Each one is modulo 1 and rounded to nearest, in units
// of 2^-64.
struct BlockStart {
    std::uint64_t value = 0;
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// M = 2^1074 exp(-(place + 1/2) 2^-43), M 2^-43 and M 2^-87.
[[nodiscard]] BlockStart start_of_places(std::uint64_t place) noexcept;

// 2^43 (1074 ln2 - ln input), 2^43 / input and 2^42 / input^2.
[[nodiscard]] BlockStart start_of_inputs(std::uint64_t input) noexcept;

// The integer nearest M of a place.
[[nodiscard]] std::uint64_t input_near_place(std::uint64_t place) noexcept;

// The midpoint nearest log(input 2^-1074): its place, and its distance in units
// of 2^-43.
struct Midpoint {
    std::uint64_t place = 0;
    double distance = 0.0;
};

[[nodiscard]] Midpoint midpoint_near_input(std::uint64_t input) noexcept;

}  // namespace fp_sweep
