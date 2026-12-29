#pragma once

// The witnesses of the operations of the two pairs of erf(double) of fixy/fp/Erf.h
// (fp_pair_witness.h).  test_fp_elementary reads them on each level of x86-64,
// and `bench_fp_sweep operations erf` proves their names for 58 changes.
//
// The margins are proven for the operations of erf_near_pair_ and erf_row_pair_,
// and no share below 1 proves them for others.  When a pair of this list moves,
// the proof does not speak about the code.  Walk erf_near_budget and
// erf_row_budget of utils/tools/fp_tables.py against the two functions again, one
// term for each round, and print the tables again.  Then make the same change in
// bench/fp_sweep_erf_forms.h, and pin the list that `bench_fp_sweep operations
// erf` writes.
//
// The rarest change moves about one pair in 2^35.  The offset of a row has no
// input here, because it is exact in each order.

#include <fixy/Core.h>

#include "fp_pair_witness.h"

namespace test_fp_erf {

using ::test_fp::PairWitness;

inline constexpr ::fixy::FixedArray<PairWitness, 42> kPairWitnesses{
    PairWitness{0x3CA004C71B346FD2ULL, 0x3CA2133B70EF28D0ULL, 0x39515695DD43E940ULL, "erf_near_pair_: the return"},
    PairWitness{0x3E602151B271DB6FULL, 0x3E6233700BC49FD5ULL, 0x3B113A3126240AA4ULL, "erf_near_pair_: zero"},
    PairWitness{0x3E573C41D9BB0369ULL, 0x3E5A37E3B8B62D0FULL, 0x3AE3C6EE24F42A64ULL, "erf_near_pair_: zero_low"},
    PairWitness{0x3E700B858BC369C0ULL, 0x3E721AD7850C52E8ULL, 0x3B19B9B244940B3EULL, "erf_near_pair_: one"},
    PairWitness{0x3E70BF820E2BB03CULL, 0x3E72E5EF4B038B17ULL, 0x3B22BC9A958C4B0AULL, "erf_near_pair_: zero_low"},
    PairWitness{0x3E70C1160018C3AEULL, 0x3E72E7B7189EBEC4ULL, 0x3B22253161F1E7BCULL, "erf_near_pair_: square_low"},
    PairWitness{0x3F9CA5A62261148FULL, 0x3FA0287D3C5F4B5AULL, 0xBC4068AA2D4C911DULL, "erf_near_pair_: one_low"},
    PairWitness{0x3F837730929CC9CDULL, 0x3F85F6C21733C41EULL, 0xBC277B82AD726D80ULL, "erf_near_pair_: zero_low"},
    PairWitness{0x3F9CD7F6DA0528F0ULL, 0x3FA044DAAD8FDC54ULL, 0xBC37C0624A97ABC6ULL, "erf_near_pair_: rest"},
    PairWitness{0x3F7D5C9E72EC8508ULL, 0x3F8090B9B886B7B7ULL, 0x3C0DC35471A43EB8ULL, "erf_near_pair_: zero"},
    PairWitness{0x3F80D6A92EA37A68ULL, 0x3F82FFF3480D8F67ULL, 0x3C1A0ABC06DD55CCULL, "erf_near_pair_: one_low"},
    PairWitness{0x3F88287F7AA84F7EULL, 0x3F8B42228F8D4A86ULL, 0x3C2DD0F756E75EFAULL, "erf_near_pair_: fourth"},
    PairWitness{0x3F9844A50881E006ULL, 0x3F9B60E8156E209BULL, 0x3C4727D095E443EBULL, "erf_near_pair_: lower"},
    PairWitness{0x3F9A0D16BD48F06EULL, 0x3F9D63A340A76ACAULL, 0xBC3AEF8F6CC94898ULL, "erf_near_pair_: one"},
    PairWitness{0x3FAADF811B4B3693ULL, 0x3FAE4B9123ECAA91ULL, 0xBC530F18D9EDA83EULL, "erf_near_pair_: upper"},
    PairWitness{0x40105FFFFFE32BC6ULL, 0x3FEFFFFFFC355DFCULL, 0x3C793E6876B6B790ULL, "erf_row_pair_: zero"},
    PairWitness{0x401706AFFB9F2413ULL, 0x3FEFFFFFFFFFFFFCULL, 0x3C8DF1CE37704A2CULL, "erf_row_pair_: four_seven"},
    PairWitness{0x400E3FFFFFCB6C40ULL, 0x3FEFFFFFD01F36A5ULL, 0xBC5DBB9630D9EB28ULL, "erf_row_pair_: product_zero_low"},
    PairWitness{0x400EC0000039E8FBULL, 0x3FEFFFFFE2BA0EACULL, 0xBC971987D2904958ULL, "erf_row_pair_: one"},
    PairWitness{0x3FFF800009C8CAC3ULL, 0x3FEFD40BD74CDBADULL, 0x3C91A948830F64BFULL, "erf_row_pair_: middle"},
    PairWitness{0x40111FFFFFE8E4B9ULL, 0x3FEFFFFFFF3E8892ULL, 0xBC6861E2A8AEDC92ULL, "erf_row_pair_: the return"},
    PairWitness{0x4011200000091FA4ULL, 0x3FEFFFFFFF3E8892ULL, 0x3C6D1C67C9E3885DULL, "erf_row_pair_: middle"},
    PairWitness{0x40129FFFA36D8B72ULL, 0x3FEFFFFFFFF9BEC3ULL, 0xBC91D7D301DCB612ULL, "erf_row_pair_: the return"},
    PairWitness{0x40131F070F208B8BULL, 0x3FEFFFFFFFFE1BB5ULL, 0x3C864E79A40515DBULL, "erf_row_level_: sum"},
    PairWitness{0x401320FAA2FF6C1AULL, 0x3FEFFFFFFFFE24A2ULL, 0x3C9A3CE0E6F1C6E0ULL, "erf_row_pair_: product_one_low"},
    PairWitness{0x3FB023A2B0C8C715ULL, 0x3FB22FE1E04A10A3ULL, 0x3C54C5B9A1446904ULL, "erf_row_level_: product_low"},
    PairWitness{0x3FB008EC20F92558ULL, 0x3FB211DBCBFF2342ULL, 0xBC3A93592190F588ULL, "erf_row_level_: the return"},
    PairWitness{0x3FB00EA500A7E610ULL, 0x3FB2184A3FA842BDULL, 0xBC35649AE670124CULL, "erf_row_pair_: outer"},
    PairWitness{0x3FB0792D31681FD0ULL, 0x3FB29003A2E654C8ULL, 0xBC3AEBE38A1C798FULL, "erf_row_pair_: deep"},
    PairWitness{0x400994FE288CA031ULL, 0x3FEFFFF32BEC39AFULL, 0x3C94AB3B5850C406ULL, "erf_row_pair_: tail"},
    PairWitness{0x3FB00753DA15715AULL, 0x3FB21010E8AC9156ULL, 0x3C57F3454266D422ULL, "erf_row_pair_: six_seven"},
    PairWitness{0x3FB00BB91CACAA3CULL, 0x3FB21501A7E189F0ULL, 0x3C4B5C9DBF0E6390ULL, "erf_row_pair_: coefficient_lows"},
    PairWitness{0x3FB0134D526CC9C4ULL, 0x3FB21D8659308913ULL, 0x3C469A62BF752CAAULL, "erf_row_pair_: middle"},
    PairWitness{0x3FB018AEE5A1D9DAULL, 0x3FB22392A66CEBC5ULL, 0x3C486DC1FF8238ACULL, "erf_row_pair_: outer"},
    PairWitness{0x3FB06A9DA5211B1FULL, 0x3FB27FA6DE9D0C98ULL, 0x3C69886D88DAA7C2ULL, "erf_row_pair_: zero"},
    PairWitness{0x3FB24B91A2283A7CULL, 0x3FB49BDBB17D302AULL, 0x3C41022474529168ULL, "erf_row_pair_: middle"},
    PairWitness{0x3FC008864E8B902DULL, 0x3FC1FF59DA0B477BULL, 0xBC5DFBC089D6C7F7ULL, "erf_row_level_: sum"},
    PairWitness{0x3FF3E3EC6EE00053ULL, 0x3FED7B0094E1FAF6ULL, 0xBC737507A730400FULL, "erf_row_pair_: fourth"},
    PairWitness{0x3FF3E51930BB54B9ULL, 0x3FED7B9140CB0A61ULL, 0x3C7ADED542E60ADEULL, "erf_row_pair_: four_five"},
    PairWitness{0x3FF3FB61A3E0A64EULL, 0x3FED8635C1391ED3ULL, 0x3C659645304C97FCULL, "erf_row_pair_: eight_ten"},
    PairWitness{0x3FF3EB900F5E36F0ULL, 0x3FED7EAB7103F216ULL, 0xBC9106363027A085ULL, "erf_row_pair_: eight_nine"},
    PairWitness{0x401520072215D56BULL, 0x3FEFFFFFFFFFFD27ULL, 0x3C867240C468D893ULL, "erf_row_pair_: one"},
};

}  // namespace test_fp_erf
