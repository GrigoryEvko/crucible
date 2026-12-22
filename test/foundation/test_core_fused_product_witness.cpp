// The witness of the order of the fused chains of foundation/core/Product.h.
//
// combine_fused_chains is the one text of the order: the library, the model of
// the tests, the net and the proof of the machine code read it.  So an error in
// the text could agree with itself.  This test compares the text with a program
// that shares no code with the tree.  That program is a recursion over plain
// arrays: at most 16 products are one chain of std::fma after a rounded product,
// and more products split at the largest power of two of chains below their
// count.  It ran one time on the draws below, and the two digests are its
// results.  GCC and Clang gave the same digests for it at three levels.
//
// The digests are constants of the order.  Do not take a new value from this
// test: a digest that does not hold means that the text of the order changed.
//
// Each product has 1 to 300 terms.  The draws are in this file, so a change of a
// draw of the other tests does not move the digests.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Reductions.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "../fused_product_rig.h"
#include "../product_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::crucible::test::fold_value;
using ::crucible::test::kDigestOffset;
using ::crucible::test::rig_alloc;

constexpr std::size_t kProducts = 6000;
constexpr std::size_t kMostTerms = 300;

// The digests of the program that shares no code with the tree.
constexpr std::uint64_t kFloatWitness = 4316829264679279041u;
constexpr std::uint64_t kDoubleWitness = 9140788458634176189u;

// The words of the draws: SplitMix64.
class Words {
    std::uint64_t state_ = 0;

public:
    explicit Words(std::uint64_t seed) noexcept : state_{seed} {}

    [[nodiscard]] std::uint64_t next() noexcept {
        state_ += 0x9E3779B97F4A7C15u;
        std::uint64_t word = state_;
        word = (word ^ (word >> 30)) * 0xBF58476D1CE4E5B9u;
        word = (word ^ (word >> 27)) * 0x94D049BB133111EBu;
        return word ^ (word >> 31);
    }
};

// A value with a drawn sign, an exponent from -12 to 12 and a drawn fraction.
template <class T>
[[nodiscard]] T draw_term(Words& words) noexcept {
    std::uint64_t const word = words.next();
    std::uint64_t const step = (word >> 52) % 25;
    if constexpr (sizeof(T) == sizeof(float)) {
        // The sign stands at bit 31, the exponent at bit 23, and the word fits in 32 bits.
        return ::fixy::bit_cast<float>(
            ::fixy::wrapping_narrow<std::uint32_t>(((word >> 63) << 31) | ((115 + step) << 23) | (word & 0x7FFFFFu)));
    } else {
        return ::fixy::bit_cast<double>(((word >> 63) << 63) | ((1011 + step) << 52) | (word & 0xFFFFFFFFFFFFFu));
    }
}

// The factors of the products of a run of terms: product k has the terms 2k and
// 2k + 1.
template <class T>
struct TermFactors {
    ::fixy::View<T const> terms{};

    [[nodiscard]] T left(std::size_t position) const noexcept { return term(2 * position); }
    [[nodiscard]] T right(std::size_t position) const noexcept { return term(2 * position + 1); }

private:
    [[nodiscard]] T term(std::size_t position) const noexcept {
        return *terms.get(position).expect("a product has its two terms");
    }
};

// The output of the door for the products of the terms: a matrix product of one
// row and one column, with a stride of two on the terms.
template <class T>
[[nodiscard]] T multiply_terms(::fixy::View<T const> terms, std::size_t depth) noexcept {
    using ::fixy::FixedArray;
    FixedArray<std::size_t, 2> const left_sizes{1, depth};
    FixedArray<std::size_t, 2> const left_strides{2 * depth, 2};
    FixedArray<std::size_t, 2> const right_sizes{depth, 1};
    FixedArray<std::size_t, 2> const right_strides{2, 1};
    auto const left =
        ::fixy::mint_strided_view(terms, left_sizes.view(), left_strides.view(), 0).expect("the terms hold the row");
    auto const right = ::fixy::mint_strided_view(terms, right_sizes.view(), right_strides.view(), 1)
                           .expect("the terms hold the column");
    auto out =
        ::crucible::test::make_matrix<T>(::crucible::test::MatrixShape{1, 1}, ::crucible::test::Layout::RowMajor, 0);
    CRUCIBLE_TEST_ASSERT(
        kTest, ::crucible::test::multiply_fused_into(out, left, right, ::crucible::test::FusedLanes::Native).is_ok());
    return out.at(0, 0);
}

// The digests of the text with the exact fma of test/exact_sum.h and of the
// door hold.
template <class T>
void test_the_text_has_the_digest_of_the_witness(std::uint64_t seed, std::uint64_t witness) {
    Words words{seed};
    std::uint64_t text_digest = kDigestOffset;
    std::uint64_t door_digest = kDigestOffset;
    for (std::size_t product = 0; product < kProducts; ++product) {
        std::size_t const depth = 1 + words.next() % kMostTerms;
        ::fixy::HeapArray<T> const terms = ::fixy::mint_heap_array_with<T>(
            rig_alloc(), ::fixy::HeapCount<T>::expect_fits(2 * depth, "the count of the terms fits a layout"),
            [&words](std::size_t) noexcept { return draw_term<T>(words); });
        ::fixy::View<T const> const view{terms.view()};
        ::crucible::test::ExactFusedOperations operations{};
        text_digest = fold_value(text_digest, ::fixy::combine_fused_chains<T>(TermFactors<T>{view}, depth, operations));
        door_digest = fold_value(door_digest, multiply_terms(view, depth));
    }
    if (text_digest != witness || door_digest != witness) {
        ::fixy::report(::fixy::Sink::Err,
                       "test_core_fused_product_witness: the digest of the text is {}, that of the door is {}, and "
                       "the witness is {}\n",
                       text_digest, door_digest, witness);
    }
    CRUCIBLE_TEST_ASSERT(kTest, text_digest == witness);
    CRUCIBLE_TEST_ASSERT(kTest, door_digest == witness);
    ::fixy::check::pass(kTest,
                        "test_core_fused_product_witness: the text of the order and the door give the digest of the "
                        "witness on {} products of {} bytes\n",
                        kProducts, sizeof(T));
}

}  // namespace

int main() {
    test_the_text_has_the_digest_of_the_witness<float>(0x7E57000000000001u, kFloatWitness);
    test_the_text_has_the_digest_of_the_witness<double>(0x7E57000000000002u, kDoubleWitness);
    return 0;
}
