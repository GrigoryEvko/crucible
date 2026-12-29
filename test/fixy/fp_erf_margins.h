#pragma once

// The error of the pair of the fast path of erf(double) against the value of
// its slow path, for test_fp_erf_double.
//
// The rounding test of the fast path is right on a row only when the margin of
// the row is at least the error of the pair at each input of the row.  An
// input with a larger error is a proof of a wrong margin, also when it is far
// from a midpoint and its result is right.  So a test of the errors finds a
// wrong margin on inputs that a test of the results cannot see.
//
// The value of the slow path has a relative error below 2^-183, so it is a
// reference for errors of 2^-70 to 2^-106.

#include <fixy/Core.h>
#include <fixy/fp/Erf.h>

#include <cstddef>
#include <cstdint>

namespace test_fp_erf {

// The pair hi + lo of the fast path at an input, and the share of the margin of
// its rounding test that it takes.
struct MeasuredPair {
    double high = 0.0;
    double low = 0.0;
    double share = 0.0;
};

// The pair at an input from 2^-61 up to the edge to 1.  Its share is the error
// |V - hi - lo| against the value V of the slow path, and the inner round of
// the rounding test, up to 2^-53 (|lo| + margin), over the margin.  A share
// above 1 proves a wrong margin.
//
// The difference is an integer in units of 2^-192.  From 1/8, V is in these
// units.  Below 1/8 the limbs hold V 2^(192 + shift), and a shift right by 52
// bits gives V 2^(shift - 52), from 1 to 4, in the same units.  The pair takes
// the same scale, a power of 2, so its scale is exact.  Each step costs less
// than one unit.
[[nodiscard]] constexpr MeasuredPair measure_pair(double magnitude) noexcept {
    namespace fd = ::fixy::fp::detail;
    bool const is_near = magnitude < 0.0625;
    fd::DoubleWord const pair = is_near ? fd::erf_near_pair_(magnitude) : fd::erf_row_pair_(magnitude);
    MeasuredPair measured{.high = pair.high, .low = pair.low};
    double const margin = is_near ? measured.high * fd::kErfMargin : fd::erf_row_of_(magnitude).margin;
    fd::ErfWideProduct const value = fd::erf_accurate_value_(magnitude);
    auto const joined = [&value](std::size_t limb) noexcept {
        return (value.limbs[limb] >> 52) | (value.limbs[limb + 1] << 12);
    };
    bool const is_scaled = value.shift != 0;
    fd::ErfWide const reference = is_scaled
                                    ? fd::ErfWide{{joined(0), joined(1), joined(2), joined(3)}}
                                    : fd::ErfWide{{value.limbs[0], value.limbs[1], value.limbs[2], value.limbs[3]}};
    // 2^(shift - 52) is 2^-E for the exponent E of the input.
    std::uint64_t const field = ::fixy::bit_cast<std::uint64_t>(magnitude) >> 52;
    double const scale = is_scaled ? ::fixy::bit_cast<double>((2046 - field) << 52) : 1.0;
    // 4 times a quarter of a part of the pair: the factor is below 1.
    fd::ErfWide const four{{0, 0, 0, 4}};
    fd::ErfWide const sum = fd::erf_wide_add_(fd::erf_wide_times_(four, measured.high * scale * 0.25),
                                              fd::erf_wide_times_(four, measured.low * scale * 0.25));
    fd::ErfWide const signed_error = fd::erf_wide_add_(reference, fd::erf_wide_negate_(sum));
    fd::ErfWide const wide_error =
        fd::erf_wide_is_negative_(signed_error) ? fd::erf_wide_negate_(signed_error) : signed_error;
    double error = 0.0;
    double unit = 0x1p-192;
    for (std::uint64_t const limb : wide_error.limbs) {
        error += static_cast<double>(limb) * unit;
        unit *= 0x1p64;
    }
    double const low = measured.low < 0.0 ? -measured.low : measured.low;
    measured.share = (error / scale + 0x1p-53 * (low + margin)) / margin;
    return measured;
}

// The input of each row with the largest share of the margin, below 1/16 first,
// then the rows 1 to 94: the output of `bench_fp_sweep margins erf`, a search
// of 2^20 inputs on each row.  The shares go from 0.264 on row 94 to 0.957 on row 40.
// clang-format off
inline constexpr ::fixy::FixedArray<std::uint64_t, 95> kErfWorstInputs{
    0x3FAFFFDF45389A8AULL, 0x3FBFFFFFAF20CA3BULL, 0x3FC7FFFFAD9AC58FULL, 0x3FC80001CFBF3DAFULL,
    0x3FD3FFEB0FD05AB4ULL, 0x3FD4000EE7DE16B4ULL, 0x3FD8000706F93098ULL, 0x3FDC00082D92D43AULL,
    0x3FE00000BD1B851BULL, 0x3FE3FFFEB1EF84E0ULL, 0x3FE5FFFEAF273428ULL, 0x3FE7FFFCA64F086AULL,
    0x3FE9FFFFD00FD97FULL, 0x3FEA0001E5633AB6ULL, 0x3FEC0007B71B7798ULL, 0x3FEFFFFC99F15840ULL,
    0x3FF0FFFECAC4D453ULL, 0x3FF1FFFFDEDBD755ULL, 0x3FF2FFFF2A73B452ULL, 0x3FF300001AFFBF48ULL,
    0x3FF4000029D0DE6BULL, 0x3FF5FFFFC13FB5E5ULL, 0x3FF6FFFFE141CF6AULL, 0x3FF7000045B60B08ULL,
    0x3FF80000051A34DEULL, 0x3FF9FFFF945646F6ULL, 0x3FFAFFFFF4251EDDULL, 0x3FFB000038A76BFDULL,
    0x3FFC0005B4D223CAULL, 0x3FFDFFFF956E5C26ULL, 0x3FFE00001EF80FA9ULL, 0x3FFF00002A5A2B33ULL,
    0x40007FFFEA4B1DC8ULL, 0x4000FFFFEAB8F135ULL, 0x40010000352704E7ULL, 0x4001FFFFF539547EULL,
    0x400200000CC13EAEULL, 0x40028000052E08B1ULL, 0x4003000001AE7557ULL, 0x4003FFFF9F53F7F0ULL,
    0x40040001CBA48DD4ULL, 0x4004FFFFC24804BAULL, 0x400500000D75D01AULL, 0x400580001124FE99ULL,
    0x40067FFFDD92F780ULL, 0x4006FFFFE982F58DULL, 0x40077FFFDA9F50D7ULL, 0x4007FFFFFD020A96ULL,
    0x40087FFFC744E5ACULL, 0x4008FFFFE5D2BAADULL, 0x4009020C15FAC35AULL, 0x400980001B4B1B8BULL,
    0x400A000016468010ULL, 0x400A8000097E210EULL, 0x400B00000BDA8887ULL, 0x400B80002537ADEFULL,
    0x400C7FFFF4DC0477ULL, 0x400CFFFFF57D43A4ULL, 0x400D000058809869ULL, 0x400DFFFFFE64CA77ULL,
    0x400E00000E8080BEULL, 0x400E8000040E8B0FULL, 0x400F7FFFF984ECA4ULL, 0x400F80001212EB15ULL,
    0x40100000044A9FEEULL, 0x4010400003489628ULL, 0x4010800001AC522CULL, 0x4010C000029076B5ULL,
    0x40113FFFFBEACEA1ULL, 0x40117FFFFF604526ULL, 0x4011BFFFFEF4C830ULL, 0x4011C000019FFA70ULL,
    0x40123FFFFF4C9E03ULL, 0x4012400000100F60ULL, 0x4012800003EFEB43ULL, 0x4012C000035BA2F8ULL,
    0x40133FFFFEB53BEEULL, 0x40137FFFFDEC7F71ULL, 0x4013800000991546ULL, 0x4013C00001078229ULL,
    0x4014000002D5EB5FULL, 0x4014400002AB40E2ULL, 0x401480000110A306ULL, 0x4014C000014F2D30ULL,
    0x40153FFFFB1EC383ULL, 0x4015414949C65FC1ULL, 0x4015BFFFFC981A92ULL, 0x4015E482AB3F959FULL,
    0x4016015ACCA58B7FULL, 0x40167EACD5008CE4ULL, 0x4016A41DE3FCB392ULL, 0x4016FFFFC29EE444ULL,
    0x40170B1B6DCA847DULL, 0x401744EC9433AB5BULL, 0x4017AD83093F9136ULL,
};

// The input 0x1.400000295dd2fp+1 of row 40, which takes 0.979 of its margin, the
// largest share that a search of 2^26 inputs on each row found.  The search of
// the table above is shorter and does not meet it.
inline constexpr std::uint64_t kErfTightestInput = 0x400400000295DD2FULL;

// For each row from 1 to 85, an input of the list erf.wc of CORE-MATH, within
// 2^-44 units in the last place of a midpoint, where the sum of the pair rounds
// to a wrong result.  Only the margin of the row sends it to the slow path.  On
// the rows 86 to 94 the error of the pair is below the distance of each input
// of the list, so the list has no such input.
inline constexpr ::fixy::FixedArray<std::uint64_t, 85> kErfHarmedInputs{
    0x3FBEA2C224FD9629ULL, 0x3FC7D22F480EF860ULL, 0x3FC88B2E71ACF479ULL, 0x3FD02C05E0A2B256ULL,
    0x3FD40E20A1A58DF4ULL, 0x3FDBD65CA141480FULL, 0x3FDC351E0DE6E2C3ULL, 0x3FE00A188A0F0C2BULL,
    0x3FE20E0672825259ULL, 0x3FE410E56016CC20ULL, 0x3FE6086D9CE634BBULL, 0x3FE80B07AAEF5728ULL,
    0x3FEA0029C446D9F0ULL, 0x3FEDF7B1FEC90E66ULL, 0x3FEE06100740ADCEULL, 0x3FF00892CC585E11ULL,
    0x3FF10695DFDCE1B6ULL, 0x3FF212F021FF6D87ULL, 0x3FF3D3F68412FF27ULL, 0x3FF4151E940FAB39ULL,
    0x3FF529D8F94B79BFULL, 0x3FF6D4B9B9D41EDDULL, 0x3FF7173A706CE18FULL, 0x3FF872075F3CFBC1ULL,
    0x3FF9FEFB767D3AF7ULL, 0x3FFAFD18F6CB0294ULL, 0x3FFB051E4F03070DULL, 0x3FFCE66DC6773950ULL,
    0x3FFDEA8316E3CF5DULL, 0x3FFEE9EC2E65D698ULL, 0x3FFFEDB0C8C27FF5ULL, 0x400036DF6EC9F5A4ULL,
    0x4000B7CDE51842D3ULL, 0x400133FEAC2B7566ULL, 0x4001811AA716B016ULL, 0x4002038396CFB0BCULL,
    0x4002EA672AAA7740ULL, 0x40030B4DC2618658ULL, 0x40038F8269967604ULL, 0x400466C097076CD1ULL,
    0x4004888EE4187A86ULL, 0x40050364DA353045ULL, 0x4005E7D6E4DF099DULL, 0x40064A9458C92E1BULL,
    0x4006A522F82F71C3ULL, 0x400717D3776E861DULL, 0x4007F86AA7E766A4ULL, 0x40082884276FE33FULL,
    0x4008FE1B7F7321B5ULL, 0x4009167DB13CA360ULL, 0x400994686B76BA73ULL, 0x400A477869BC7E3EULL,
    0x400A8A3DDEA21094ULL, 0x400B72BA609D566FULL, 0x400BE9F81BC64904ULL, 0x400C36C348FE3103ULL,
    0x400CC88D1F7990AFULL, 0x400D6BE3CA2A51C5ULL, 0x400DEAE39ADB1D38ULL, 0x400E28470F4CD602ULL,
    0x400EC7CCC5496AC9ULL, 0x400F6ADAA1976FCFULL, 0x400FA4C32F1FF614ULL, 0x401013A2E62968A7ULL,
    0x40107A5AD48A4419ULL, 0x4010854C3B595D8CULL, 0x4010ED1C0C1EBF1CULL, 0x401109A654BD291EULL,
    0x40117A75A42C1142ULL, 0x40118B63AF76DE9AULL, 0x4011C3D57FFB5DFCULL, 0x40123BE2FFC13194ULL,
    0x401245F1E09376DAULL, 0x4012912A27E761DEULL, 0x4012DB473848DF05ULL, 0x40133AE81B2D5268ULL,
    0x40136B487B28AAABULL, 0x4013B383B1ED4E4CULL, 0x4013ED7A5706A956ULL, 0x4014255D9FAB09D4ULL,
    0x4014517CC09C2500ULL, 0x40149BA46E442FCFULL, 0x4014DC1F2F751C70ULL, 0x40152761B999096AULL,
    0x401566B0A5CF6181ULL,
};
// clang-format on

}  // namespace test_fp_erf
