// The correct round of erf(double) of fixy/fp: the hard inputs, a sample
// against a digest of CORE-MATH, and the slow path on its own.
//
// Each expected value comes from cr_erf of the pinned CORE-MATH.  The test
// checks three things:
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

// The digest of a function on the sample.  O(4 * kRegionCount).
template <class Function>
[[nodiscard]] std::uint64_t digest_of(Function const& function) noexcept {
    std::uint64_t digest = kFnvOffset;
    for (Region const& region : kRegions) {
        for (std::uint64_t index = 0; index < kRegionCount; ++index) {
            std::uint64_t const word = bits_of(function(input_of(region, index)));
            for (int byte = 0; byte < 8; ++byte)
                digest = (digest ^ ((word >> (8 * byte)) & 0xFFu)) * kFnvPrime;
        }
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

}  // namespace

int main() {
    test_the_hard_inputs();
    test_the_sample_gives_the_digest_of_core_math();
    return 0;
}
