#pragma once

// The type of an entry of a list of witnesses: an input whose pair h + l of a
// fast path of fixy/fp moves when the operation changes, and its right pair.
//
// The error budgets of utils/tools/fp_tables.py count the operations of a pair.
// So a list has an input for each change of one operation: a fused step as two
// rounds, two rounds as one, another order of the terms of a sum or of a
// polynomial, and a low part that is left out.  The first pair of the list that
// moves names the variable of the header whose operation changed.
// `bench_fp_sweep operations FUNCTION` proves it for each change, and it writes
// the list (bench/fp_sweep_operations.h).

#include <fixy/Core.h>

#include <cstdint>

namespace test_fp {

struct PairWitness {
    std::uint64_t input = 0;
    std::uint64_t high = 0;
    std::uint64_t low = 0;
    ::fixy::TextView operation{};
};

}  // namespace test_fp
