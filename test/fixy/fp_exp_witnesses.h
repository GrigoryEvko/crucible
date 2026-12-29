#pragma once

// The witnesses of the operations of exp_bounded_v1 of fixy/fp/ExpBounded.h
// (fp_pair_witness.h).  test_fp_elementary reads them on each level of x86-64, and
// `bench_fp_sweep operations exp` proves their names.
//
// The bits of version 1 never change.  So when a result of this list moves, take
// the change of fixy/fp/ExpBounded.h or of a constant of fixy/fp/Exp.h back.
//
// Some changes move so few results that a search of random inputs does not meet
// them.  Their inputs come from these walks:
//   - The second sum and r^4: for |x| < ln2/256, k is 0, and a vector loop reads
//     2^42 inputs.
//   - The second step of the reduction: x - k L1 is a multiple of the unit of r.
//     So the round depends only on k and on the binade of r.  A walk of each k
//     and each binade gives the pairs that differ, such as k = 126868 with
//     2^-14 <= |r| < 2^-13, where each r moves.
//   - C4 + r C5: for k = 0, the two forms differ only next to a tie of this sum.
//     A walk of the r next to each tie, for 2^-9 < |r|, gave three inputs.

#include <fixy/Core.h>

#include "fp_pair_witness.h"

namespace test_fp_exp {

using ::test_fp::PairWitness;

inline constexpr ::fixy::FixedArray<PairWitness, 20> kBoundedWitnesses{
    PairWitness{0xC08628550F0A4B0FULL, 0x000864C5CD8A1C97ULL, 0, "a subnormal result: low or rest left out"},
    PairWitness{0xBCA8000000000000ULL, 0x3FEFFFFFFFFFFFFFULL, 0, "tiny_top: a larger limit"},
    PairWitness{0xBE3FFDBC9C001E40ULL, 0x3FEFFFFFFC00486DULL, 0, "tiny_top: a larger limit"},
    PairWitness{0x4082F098219EABAEULL, 0x7694D3A2920AFFE1ULL, 0, "past the range up: two rounds"},
    PairWitness{0xBF6561C0A4209F8AULL, 0x3FEFEAA562808E1DULL, 0, "sum: the second sum with two rounds"},
    PairWitness{0xC060E7BA17C277E6ULL, 0x33BD9B1493875FC8ULL, 0, "sum: tail after the first sum"},
    PairWitness{0xC065F6C0C36C75D4ULL, 0x3016AAEFB7AE1AD8ULL, 0, "sum: tau r added to tail"},
    PairWitness{0x407D564B038F448EULL, 0x6A42451FFB8214CAULL, 0, "rounded: k from one fma, as in exp_pair_"},
    PairWitness{0xC081DE05DD39BF0BULL, 0x0C6191B957811BC7ULL, 0, "past the range down: two rounds"},
    PairWitness{0xC086249DD8411433ULL, 0x000D5B07991EAD89ULL, 0, "sum: tail left out"},
    PairWitness{0x4085782344F82B27ULL, 0x7DE1D4CEB88F964BULL, 0, "reduced: the second step with two rounds"},
    PairWitness{0xC0862914221FBBFAULL, 0x0007A55D340EA135ULL, 0, "a subnormal result: low with two rounds"},
    PairWitness{0x3F5F32687F424302ULL, 0x3FF007CE810E89A3ULL, 0, "sum: the polynomial in the form of Horner"},
    PairWitness{0x4076840162F9ADE8ULL, 0x606A9045CCD577FFULL, 0, "sum: the polynomial joined first, as in exp_pair_"},
    PairWitness{0x406DBC3FC7C06354ULL, 0x55624812997EE1FFULL, 0, "the last fma: two rounds"},
    PairWitness{0x407798B9C9251E10ULL, 0x61F9AF2F021AE09DULL, 0, "sum: the first sum with two rounds"},
    PairWitness{0xBF6558F290E9E1F8ULL, 0x3FEFEAAE2AB4CEA0ULL, 0, "sum: r^4 as (r^2 r) r"},
    PairWitness{0xBF65E34D02475D88ULL, 0x3FEFEA242D9AE83FULL, 0, "high_pair: two rounds"},
    PairWitness{0xBF65FAB9A73E855EULL, 0x3FEFEA0CD0FEB3D8ULL, 0, "low_pair: two rounds"},
    PairWitness{0xC086212BA2424D17ULL, 0x00148BF65336EA81ULL, 0, "a subnormal result: a bound of 2"},
};

}  // namespace test_fp_exp
