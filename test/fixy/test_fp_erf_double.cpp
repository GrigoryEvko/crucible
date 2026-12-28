// The correct round of erf(double) of fixy/fp: the hard inputs, a sample
// against a digest of CORE-MATH, and the slow path on its own.
//
// Each expected value comes from cr_erf of the pinned CORE-MATH.  The test
// checks six things:
//   - Each input of fp_erf_hard_cases.h gives its correctly rounded result,
//     through erf, and through the slow path detail::erf_accurate_ for each
//     input of its range 2^-61 <= |x| < kErfOneFrom.
//   - The sample, four regions of 2^14 inputs, gives the digest of cr_erf on
//     the same inputs.  The regions: the bit patterns of the positive inputs
//     below the edge to 1, the bit patterns below 2^-61 of the tiny path, the
//     values from -6 to 6, and the values of the first rows, 1/16 to 1/8.
//   - The slow path on its own gives the same digest: each input of the
//     sample in its range takes the slow path, and each other input takes
//     erf.  So the slow path is correct on the inputs that the fast path
//     answers too.
//   - The margin of each row covers the error of the pair, against the value of
//     the slow path (fp_erf_margins.h): on the worst known input of the row and
//     on a sample of it.  The worst input takes more than a quarter of the
//     margin, so a margin that is four times too small fails the test on each
//     row.  The gate test fp_tables_erf_margins proves the exact margin for the
//     operations that the generator counts.
//   - The operations of the pairs are those that the generator counts.  An
//     input for each operation gives its right pair (kPairWitnesses), and so
//     does the sample of each row, through one digest.
//   - On each row from 1 to 85, one input whose pair rounds to a wrong result
//     gives the correct result through erf.
//
// The proof of the correct round is the error budget and the coverage text
// of fixy/fp/Erf.h, which `utils/tools/fp_tables.py erf` prints: the list
// erf.wc of CORE-MATH from 2^-61, with its closest input at 2^-61.65 units in
// the last place from a midpoint, and the exact scan of the tiny range.  The
// sweeps `bench_fp_sweep hard erf`, `slow erf` and `tiny erf` run the list,
// the slow path alone and the tiny path against MPFR and CORE-MATH.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/fp/Erf.h>
#include <foundation/effects/Effect.h>

#include "fp_erf_hard_cases.h"
#include "fp_erf_margins.h"

#include <cstdint>

namespace {

namespace fh = ::test_fp_erf;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The digest of cr_erf of the pinned CORE-MATH on the sample: FNV-1a of 64
// bits over the bits of each result, in the order of the sample.
constexpr std::uint64_t kCoreMathDigest = 0x3E29B6787697BEF8ULL;

// The count of the inputs of each region of the sample.
constexpr std::uint64_t kRegionCount = std::uint64_t{1} << 14;

constexpr std::uint64_t kFnvOffset = 0xCBF29CE484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001B3ULL;

// A region of the sample: values from start to start + width, or the bit
// patterns from first_bits on, bit_count of them.
struct Region {
    bool is_bits = false;
    double start = 0.0;
    double width = 0.0;
    std::uint64_t first_bits = 0;
    std::uint64_t bit_count = 0;
};

constexpr ::fixy::FixedArray<Region, 4> kRegions{
    Region{true, 0.0, 0.0, 1, 0x4017AFB48DC96627ULL - 1},
    Region{true, 0.0, 0.0, 1, 0x3C20000000000000ULL - 1},
    Region{false, -6.0, 12.0, 0, 0},
    Region{false, 0.0625, 0.0625, 0, 0},
};

// Reading through a volatile keeps the optimizer from folding a call into a
// constant, so each call runs the code of the build.
[[nodiscard]] double opaque_double(std::uint64_t bits) noexcept {
    volatile std::uint64_t sink = bits;
    return ::fixy::bit_cast<double>(std::uint64_t{sink});
}

[[nodiscard]] std::uint64_t bits_of(double value) noexcept { return ::fixy::bit_cast<std::uint64_t>(value); }

// The input of a region at an index of its walk, from a Weyl step.
[[nodiscard]] double input_of(Region const& region, std::uint64_t index) noexcept {
    std::uint64_t const step = (index + 1) * 0x9E3779B97F4A7C15ULL;
    if (region.is_bits) return opaque_double(region.first_bits + step % region.bit_count);
    double const unit = static_cast<double>(step >> 11) * 0x1p-53;
    return opaque_double(bits_of(region.start + region.width * unit));
}

// The slow path for an input of its range, with the sign of the input, and
// erf for each other input.
[[nodiscard]] double slow_or_erf(double value) noexcept {
    double const magnitude = value < 0.0 ? -value : value;
    if (!(magnitude >= 0x1p-61 && magnitude < ::fixy::fp::detail::kErfOneFrom)) return ::fixy::fp::erf(value);
    double const slow = ::fixy::fp::detail::erf_accurate_(magnitude);
    return value < 0.0 ? -slow : slow;
}

void test_the_hard_inputs() {
    for (fh::HardCase const& item : fh::kErfHardCases) {
        double const input = opaque_double(item.input);
        std::uint64_t const got = bits_of(::fixy::fp::erf(input));
        if (got != item.expected) {
            ::fixy::report(::fixy::Sink::Err,
                           "test_fp_erf_double: erf of 0x{} gives 0x{}, the expected bits are 0x{}\n",
                           ::fixy::Hex<16>{item.input}, ::fixy::Hex<16>{got}, ::fixy::Hex<16>{item.expected});
        }
        CRUCIBLE_TEST_ASSERT(kTest, got == item.expected);
        std::uint64_t const slow = bits_of(slow_or_erf(input));
        if (slow != item.expected) {
            ::fixy::report(::fixy::Sink::Err,
                           "test_fp_erf_double: the slow path of 0x{} gives 0x{}, the expected bits are 0x{}\n",
                           ::fixy::Hex<16>{item.input}, ::fixy::Hex<16>{slow}, ::fixy::Hex<16>{item.expected});
        }
        CRUCIBLE_TEST_ASSERT(kTest, slow == item.expected);
    }
    ::fixy::check::pass(kTest, "test_fp_erf_double: {} hard inputs are correctly rounded\n", fh::kErfHardCases.size());
}

// The digest with the bytes of one more word.
[[nodiscard]] std::uint64_t fold_word(std::uint64_t digest, std::uint64_t word) noexcept {
    for (int byte = 0; byte < 8; ++byte)
        digest = (digest ^ ((word >> (8 * byte)) & 0xFFu)) * kFnvPrime;
    return digest;
}

// The digest of a function on the sample.  O(4 * kRegionCount).
template <class Function>
[[nodiscard]] std::uint64_t digest_of(Function const& function) noexcept {
    std::uint64_t digest = kFnvOffset;
    for (Region const& region : kRegions) {
        for (std::uint64_t index = 0; index < kRegionCount; ++index)
            digest = fold_word(digest, bits_of(function(input_of(region, index))));
    }
    return digest;
}

void test_the_sample_gives_the_digest_of_core_math() {
    std::uint64_t const digest = digest_of([](double value) noexcept { return ::fixy::fp::erf(value); });
    std::uint64_t const slow_digest = digest_of([](double value) noexcept { return slow_or_erf(value); });
    if (digest != kCoreMathDigest || slow_digest != kCoreMathDigest) {
        ::fixy::report(::fixy::Sink::Err,
                       "test_fp_erf_double: the digests of erf and of the slow path are 0x{} and 0x{}, the digest "
                       "of CORE-MATH is 0x{}\n",
                       ::fixy::Hex<16>{digest}, ::fixy::Hex<16>{slow_digest}, ::fixy::Hex<16>{kCoreMathDigest});
    }
    CRUCIBLE_TEST_ASSERT(kTest, digest == kCoreMathDigest);
    CRUCIBLE_TEST_ASSERT(kTest, slow_digest == kCoreMathDigest);
    ::fixy::check::pass(kTest, "test_fp_erf_double: erf and the slow path give the digest of CORE-MATH\n");
}

// The count of the inputs of the sample of the margin on each row.
constexpr std::uint64_t kRowSampleCount = 256;

// The digest of the pairs hi + lo of the fast path on that sample, the high part
// first.  kPairWitnesses finds a change of one operation, and the digest finds a
// change that this list does not know and that moves a pair on some row at more
// than about one input in 2^14.  The comment of the list tells what to do.
constexpr std::uint64_t kPairDigest = 0xAB54FFB0024DC30AULL;

// The pair at each witness.  The first one that moves names the operation.
void test_the_operations_of_the_pairs() {
    for (fh::PairWitness const& witness : fh::kPairWitnesses) {
        fh::MeasuredPair const pair = fh::measure_pair(opaque_double(witness.input));
        bool const is_same = bits_of(pair.high) == witness.high && bits_of(pair.low) == witness.low;
        if (!is_same) {
            ::fixy::report(::fixy::Sink::Err,
                           "test_fp_erf_double: an operation changed at `{}` of Erf.h: the pair of 0x{} is 0x{} 0x{}.  "
                           "The margins are not proven for it: read the comment of kPairWitnesses\n",
                           witness.operation, ::fixy::Hex<16>{witness.input}, ::fixy::Hex<16>{bits_of(pair.high)},
                           ::fixy::Hex<16>{bits_of(pair.low)});
        }
        CRUCIBLE_TEST_ASSERT(kTest, is_same);
    }
    ::fixy::check::pass(kTest, "test_fp_erf_double: the pairs of {} witnesses give the proven operations\n",
                        fh::kPairWitnesses.size());
}

// The margin below 1/16 (row 0) and of each row.  The error of a pair is
// largest at the edges of a row, so the third power of the walk puts most
// inputs of the sample there.  O(95 * kRowSampleCount) slow values.
void test_the_margin_of_each_row() {
    double least = 1.0;
    double const tightest = fh::measure_pair(opaque_double(fh::kErfTightestInput)).share;
    double largest = tightest;
    std::uint64_t digest = kFnvOffset;
    std::uint32_t row = 0;
    for (std::uint64_t const worst : fh::kErfWorstInputs) {
        double const input = opaque_double(worst);
        double const edge = static_cast<double>(row) * 0.0625;
        CRUCIBLE_TEST_ASSERT(kTest, input >= edge && input < edge + 0.0625);
        double const share = fh::measure_pair(input).share;
        least = share < least ? share : least;
        largest = share > largest ? share : largest;
        for (std::uint64_t index = 0; index < kRowSampleCount; ++index) {
            double const unit = static_cast<double>(((index + 1) * 0x9E3779B97F4A7C15ULL) >> 11) * 0x1p-53;
            double const depth = 0.0625 * unit * unit * unit;
            double const sampled = (index & 1u) == 0 ? edge + depth : edge + 0.0625 - depth;
            if (!(sampled >= 0x1p-61 && ::fixy::fp::erf(sampled) < 1.0)) continue;
            fh::MeasuredPair const pair = fh::measure_pair(opaque_double(bits_of(sampled)));
            digest = fold_word(fold_word(digest, bits_of(pair.high)), bits_of(pair.low));
            largest = pair.share > largest ? pair.share : largest;
        }
        ++row;
    }
    if (digest != kPairDigest) {
        ::fixy::report(::fixy::Sink::Err,
                       "test_fp_erf_double: the pairs of the fast path have the digest 0x{}, and the proven ones have "
                       "0x{}.  Walk the budgets of utils/tools/fp_tables.py against the code before you pin it\n",
                       ::fixy::Hex<16>{digest}, ::fixy::Hex<16>{kPairDigest});
    }
    CRUCIBLE_TEST_ASSERT(kTest, digest == kPairDigest);
    if (!(least > 0.25 && tightest > 0.975 && largest <= 1.0)) {
        ::fixy::report(::fixy::Sink::Err,
                       "test_fp_erf_double: the inputs take {} to {} of the margins, and 0.25 to 1 is right.  The "
                       "tightest input of row 40 takes {}\n",
                       ::fixy::Fixed<4>{least}, ::fixy::Fixed<4>{largest}, ::fixy::Fixed<4>{tightest});
    }
    CRUCIBLE_TEST_ASSERT(kTest, least > 0.25 && tightest > 0.975 && largest <= 1.0);
    ::fixy::check::pass(kTest,
                        "test_fp_erf_double: the margin holds below 1/16 and on {} rows, and the worst inputs take "
                        "{} to {} of it\n",
                        row - 1, ::fixy::Fixed<3>{least}, ::fixy::Fixed<3>{largest});
}

// The sum of the pair rounds to a wrong result at each input, and erf gives
// the correct one, because the margin of the row refuses the pair.
void test_the_harmed_inputs() {
    for (std::uint64_t const harmed : fh::kErfHarmedInputs) {
        double const input = opaque_double(harmed);
        ::fixy::fp::detail::DoubleWord const pair = ::fixy::fp::detail::erf_row_pair_(input);
        std::uint64_t const correct = bits_of(::fixy::fp::detail::erf_accurate_(input));
        CRUCIBLE_TEST_ASSERT(kTest, bits_of(pair.high + pair.low) != correct);
        CRUCIBLE_TEST_ASSERT(kTest, bits_of(::fixy::fp::erf(input)) == correct);
    }
    ::fixy::check::pass(kTest, "test_fp_erf_double: {} inputs with a wrong pair give the correct result\n",
                        fh::kErfHarmedInputs.size());
}

}  // namespace

int main() {
    // A changed operation gets its name before a result differs.
    test_the_operations_of_the_pairs();
    test_the_hard_inputs();
    test_the_sample_gives_the_digest_of_core_math();
    test_the_margin_of_each_row();
    test_the_harmed_inputs();
    return 0;
}
