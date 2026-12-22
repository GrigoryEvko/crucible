#pragma once

// The units of test_core_fused_product for the levels x86-64 to x86-64-v4, and
// the digest of the outputs of fixed draws.  The build compiles
// fused_product_unit_v1.cpp with -march=x86-64 and each other unit with
// -march=x86-64-v2, -v3 or -v4.  The units of v1 and v2 have no fma instruction,
// so they run the forms of foundation/core/Float.h.  The unit of the test takes
// the target of its preset.  Each unit computes the digests with its own bodies,
// and each digest is the same.  A unit runs only on a host of its level.
//
// The build compiles the unit of a level only when the level of the build is a
// different level (test/foundation/CMakeLists.txt).  The definitions
// CRUCIBLE_TEST_HAS_V1_UNIT to CRUCIBLE_TEST_HAS_V4_UNIT tell the test which
// units the build has.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include "../fused_product_rig.h"
#include "../product_rig.h"
#include "philox_stream.h"

#include <cstddef>
#include <cstdint>

namespace crucible::test {

// The digests of the fixed draws for the two element types.
struct FusedDigests {
    std::uint64_t float_digest = 0;
    std::uint64_t double_digest = 0;
};

namespace {

// The digest of the products of fixed draws at each edge depth, on the row path
// and on the scalar path, with the native lanes of the unit.
template <class T>
[[nodiscard]] std::uint64_t digest_of_fused_draws(::fixy::TestRunnerCtx const& test) noexcept {
    PhiloxStream stream{0x9D0C0000000000F1u};
    std::uint64_t digest = kDigestOffset;
    for (std::size_t const depth : kEdgeDepths) {
        Matrix<T> left = make_matrix<T>(MatrixShape{2, depth}, Layout::RowMajor, 0);
        Matrix<T> right = make_matrix<T>(MatrixShape{depth, 21}, Layout::RowMajor, 0);
        fill_matrix(left, stream, 12);
        fill_matrix(right, stream, 12);
        for (Layout const layout : ::fixy::FixedArray<Layout, 2>{Layout::RowMajor, Layout::Spread}) {
            Matrix<T> out = make_matrix<T>(MatrixShape{2, 21}, layout, 0);
            CRUCIBLE_TEST_ASSERT(test, multiply_fused_into(out, left.view(), right.view(), FusedLanes::Native).is_ok());
            for (std::size_t row = 0; row < 2; ++row) {
                for (std::size_t column = 0; column < 21; ++column) {
                    digest = fold_value(digest, out.at(row, column));
                }
            }
        }
    }
    return digest;
}

[[nodiscard]] FusedDigests fused_digests_of_this_unit(::fixy::TestRunnerCtx const& test) noexcept {
    return FusedDigests{digest_of_fused_draws<float>(test), digest_of_fused_draws<double>(test)};
}

}  // namespace

[[nodiscard]] FusedDigests fused_digests_of_v1_unit() noexcept;
[[nodiscard]] FusedDigests fused_digests_of_v2_unit() noexcept;
[[nodiscard]] FusedDigests fused_digests_of_v3_unit() noexcept;
[[nodiscard]] FusedDigests fused_digests_of_v4_unit() noexcept;

}  // namespace crucible::test
