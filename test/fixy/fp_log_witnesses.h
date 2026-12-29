#pragma once

// The witnesses of the operations of the two pairs of log(double) of fixy/fp/Log.h
// (fp_pair_witness.h).  test_fp_elementary reads them on each level of x86-64,
// and `bench_fp_sweep operations log` proves their names.
//
// log(double) and log_bounded_v1 both read these pairs.  So a changed operation
// breaks the proof of the rounding test, and it changes the bits of version 1 of
// the bounded recipe.  When a pair of this list moves:
//   - Give fixy/fp/LogBounded.h a copy of the pair of version 1.
//   - Walk log_fast_budget and log_near_budget of utils/tools/fp_tables.py against
//     the new code, one term for each round, and print the budgets again.
//   - Make the same change in bench/fp_sweep_log_forms.h, and pin the list that
//     `bench_fp_sweep operations log` writes.
// The reduction, e ln2_high + l1 and the multiplies by -1/2 have no input here,
// because they are exact in each form.
//
// Two changes move so few pairs that the search of the sweep, which stops after
// 2^40 inputs, can miss them: the split of B4 + r B5 and that of P6 z^2.  Their
// inputs come from a walk that first compares the changed step alone: 2^40
// inputs from 1 + 2^-10 to 1 + 2^-9 gave one, and 2^42 inputs in the last eighth
// of the rows 221, 277, 311 and 342, where |z| is largest, gave six.

#include <fixy/Core.h>

#include "fp_pair_witness.h"

namespace test_fp_log {

using ::test_fp::PairWitness;

inline constexpr ::fixy::FixedArray<PairWitness, 18> kPairWitnesses{
    PairWitness{0x3FF005C6E63618CBULL, 0x3F57176CE782368FULL, 0x3E100C9D86C99A7DULL, "log_near_pair_: square"},
    PairWitness{0x3FEFF01FF05DEDBDULL, 0xBF5FC7FF73A75BC2ULL, 0xBE24DE562C9892F1ULL, "log_near_pair_: head"},
    PairWitness{0x3FEFF135E51E9456ULL, 0xBF5D9B0B96D006B9ULL, 0xBE20DF0554402DCEULL, "log_near_pair_: tail"},
    PairWitness{0x3FEFF089F16C9B40ULL, 0xBF5EF39587FF341FULL, 0xBE2346EBBF4AB91DULL, "log_near_pair_: curve"},
    PairWitness{0x3FEFFF8BB4B590B0ULL, 0xBF0D130770259993ULL, 0xBD30000003D5B3A2ULL, "log_near_pair_: the return"},
    PairWitness{0x3FEFF0D5691A8CE5ULL, 0xBF5E5C5DF10C33C5ULL, 0xBE2231DD090B46D0ULL, "log_near_pair_: tail"},
    PairWitness{0x3FF0078137289D15ULL, 0x3F5DFDD25AD8E702ULL, 0x3E21965D7FEB9039ULL, "log_near_pair_: tail"},
    PairWitness{0x3FF077CAA6EACCBCULL, 0x3F9D84DA02AD48B7ULL, 0xBEA4613A9C69A563ULL, "log_pair_: polynomial"},
    PairWitness{0x3FE6F582D37111ACULL, 0xBFD53FE3E1F474B6ULL, 0xBE831D5E62DAE04CULL, "log_pair_: head"},
    PairWitness{0x3FEA5DD62543CC0DULL, 0xBFC8C92C4172EC71ULL, 0xBE9FF3E84BFB88D1ULL, "log_pair_: high_part"},
    PairWitness{0x3FF1CA131667AFB2ULL, 0x3FBB239108BF1C5EULL, 0xBD2E4A1B22C3A24CULL, "log_pair_: the return"},
    PairWitness{0x3FE6B6E919132ED0ULL, 0xBFD5EF5307EF75F9ULL, 0xBE9F71069D5F7659ULL, "log_pair_: fourth"},
    PairWitness{0x3FE6BF50EF827BD5ULL, 0xBFD5D7A82E34113DULL, 0xBEA1ADA966B8BA54ULL, "log_pair_: low_pair"},
    PairWitness{0x3FED8F87F47D72F5ULL, 0xBFB44C5E3E71DF1BULL, 0xBEAEB1AE5CE69176ULL, "log_pair_: high_part"},
    PairWitness{0x41028E0C1FECDEC1ULL, 0x4027DD00ACA9BBA3ULL, 0xBD8C34EBC4A0CAD1ULL, "log_pair_: rest"},
    PairWitness{0x40032759FD55496DULL, 0x3FEBF012156226C2ULL, 0xBE90C248D7700000ULL, "log_pair_: rest"},
    PairWitness{0x4004F638AA39F434ULL, 0x3FEED3078293F3FBULL, 0xBE80840A502BCED6ULL, "log_pair_: head"},
    PairWitness{0x60F135B25C82B78CULL, 0x4076E0DFA30E4FB7ULL, 0xBDE573FAA18E1D0AULL, "log_pair_: rest"},
};

}  // namespace test_fp_log
