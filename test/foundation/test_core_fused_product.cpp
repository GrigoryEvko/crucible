// Tests of multiply_by_fused_chains of foundation/core/Product.h:
//   - the checks of fused_product_checks.h, for the floats in this unit and for
//     the doubles in fused_product_unit_double.cpp
//   - the two errors write nothing
//   - a digest of the outputs of fixed draws holds at each level of x86-64

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Reductions.h>
#include <fixy/check/Check.h>

#include <foundation/effects/Effect.h>
#include <foundation/os/X86Level.h>

#include "../exact_sum.h"
#include "../fused_product_rig.h"
#include "../product_rig.h"
#include "fused_product_checks.h"
#include "fused_product_units.h"
#include "philox_stream.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::crucible::test::bits_of_float;
using ::crucible::test::FusedDigests;
using ::crucible::test::FusedLanes;
using ::crucible::test::Layout;
using ::crucible::test::make_matrix;
using ::crucible::test::Matrix;
using ::crucible::test::MatrixShape;
using ::crucible::test::multiply_fused_into;
using ::crucible::test::PhiloxStream;
using ::fixy::FixedArray;

// The errors come before the first write.
void test_the_errors_write_nothing() {
    PhiloxStream stream{0x9D0C000000000013u};
    Matrix<float> left = make_matrix<float>(MatrixShape{3, 4}, Layout::RowMajor, 0);
    Matrix<float> right = make_matrix<float>(MatrixShape{5, 2}, Layout::RowMajor, 0);
    ::crucible::test::fill_matrix(left, stream, 4);
    ::crucible::test::fill_matrix(right, stream, 4);
    Matrix<float> out = make_matrix<float>(MatrixShape{3, 2}, Layout::RowMajor, 0);
    auto const shape_error = multiply_fused_into(out, left.view(), right.view(), FusedLanes::Native);
    CRUCIBLE_TEST_ASSERT(kTest, shape_error.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, shape_error.err().value_or(::fixy::ProductError::OutputOverlapsInput)
                                    == ::fixy::ProductError::ShapeMismatch);
    for (float const value : out.values) {
        CRUCIBLE_TEST_ASSERT(kTest, bits_of_float(value) == 0u);
    }
    // The output is the left factor itself.
    Matrix<float> square = make_matrix<float>(MatrixShape{4, 4}, Layout::RowMajor, 0);
    Matrix<float> other = make_matrix<float>(MatrixShape{4, 4}, Layout::RowMajor, 0);
    ::crucible::test::fill_matrix(square, stream, 4);
    ::crucible::test::fill_matrix(other, stream, 4);
    ::fixy::HeapArray<float> const before = ::fixy::mint_heap_array_copy(::crucible::test::rig_alloc(), square.values);
    FixedArray<std::size_t, 2> const sizes{4, 4};
    FixedArray<std::size_t, 2> const strides{4, 1};
    auto [overlap, back] = ::fixy::with_mut(std::move(square.values), [&](auto run) noexcept {
        ::fixy::StridedView<float const, 2> const self_view =
            ::fixy::mint_strided_view(::fixy::View<float const>{run.view()}, sizes.view(), strides.view(), 0)
                .expect("the square fits");
        auto target =
            ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0).expect("the square fits");
        return ::fixy::multiply_by_fused_chains(target, ::fixy::side_as<::fixy::side::LeftFactor>(self_view),
                                                ::fixy::side_as<::fixy::side::RightFactor>(other.view()));
    });
    CRUCIBLE_TEST_ASSERT(kTest, overlap.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, overlap.err().value_or(::fixy::ProductError::ShapeMismatch)
                                    == ::fixy::ProductError::OutputOverlapsInput);
    for (std::size_t position = 0; position < 16; ++position) {
        CRUCIBLE_TEST_ASSERT(kTest,
                             bits_of_float(*back.view().get(position).expect("a position in the square"))
                                 == bits_of_float(*before.view().get(position).expect("a position in the copy")));
    }
    ::fixy::check::pass(kTest,
                        "test_core_fused_product: a wrong shape and an overlap give an error and write nothing\n");
}

// The digests of the fixed draws of fused_product_units.h, which each build and
// each level gives.  The order fixes each bit, so a change of a digest is a
// change of the stated order or of a draw.  Take a new digest only from two
// units of different levels that agree, and give the reason in the change.
inline constexpr std::uint64_t kFloatDigest = 14027065309549643345u;
inline constexpr std::uint64_t kDoubleDigest = 15299901281124589409u;

[[nodiscard]] bool agree_with_the_constants(FusedDigests digests) noexcept {
    bool const is_agreed = digests.float_digest == kFloatDigest && digests.double_digest == kDoubleDigest;
    if (!is_agreed) {
        ::fixy::report(::fixy::Sink::Err, "test_core_fused_product: the digests are {} and {}\n", digests.float_digest,
                       digests.double_digest);
    }
    return is_agreed;
}

// The digests of this unit, and of the unit of each level that the build has
// and the host runs, hold.
void test_the_digests_hold() {
    bool is_each = agree_with_the_constants(::crucible::test::fused_digests_of_this_unit(kTest));
    std::size_t units = 1;
#if defined(__x86_64__)
    namespace os = ::foundation::os;
    os::X86Level const host = os::x86_level_of(os::read_x86_feature_words());
    if constexpr (CRUCIBLE_TEST_HAS_V1_UNIT != 0) {
        is_each = agree_with_the_constants(::crucible::test::fused_digests_of_v1_unit()) && is_each;
        ++units;
    }
    if constexpr (CRUCIBLE_TEST_HAS_V2_UNIT != 0) {
        if (host >= os::X86Level::v2) {
            is_each = agree_with_the_constants(::crucible::test::fused_digests_of_v2_unit()) && is_each;
            ++units;
        }
    }
    if constexpr (CRUCIBLE_TEST_HAS_V3_UNIT != 0) {
        if (host >= os::X86Level::v3) {
            is_each = agree_with_the_constants(::crucible::test::fused_digests_of_v3_unit()) && is_each;
            ++units;
        }
    }
    if constexpr (CRUCIBLE_TEST_HAS_V4_UNIT != 0) {
        if (host >= os::X86Level::v4) {
            is_each = agree_with_the_constants(::crucible::test::fused_digests_of_v4_unit()) && is_each;
            ++units;
        }
    }
#endif
    CRUCIBLE_TEST_ASSERT(kTest, is_each);
    ::fixy::check::pass(kTest, "test_core_fused_product: the digests of the fixed draws hold in {} units\n", units);
}

}  // namespace

int main() {
    ::crucible::test::check_the_fused_products<float>(kTest);
    ::crucible::test::check_the_fused_products_of_doubles();
    test_the_errors_write_nothing();
    test_the_digests_hold();
    return 0;
}
