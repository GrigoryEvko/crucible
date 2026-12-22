#pragma once

// The rig of the tests of the matrix product in fused chains
// (foundation/core/Product.h), on the matrices of test/product_rig.h: the
// scalar model of the order, the check of its error bound, and the calls of its
// doors.
//
// The model runs combine_fused_chains, the one text of the order.  The net of
// the order proves that text (test_net_reductions_match_product), and the digest
// of a program that shares no code with the tree is its witness
// (test_core_fused_product_witness).  The model gives the text the exact fma of
// test/exact_sum.h, which reads no fma of the library.
//
// A unit of a level of x86-64 includes this header too.  Each name whose body
// reads the target is in an unnamed namespace, so each unit keeps its own body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Reductions.h>
#include <fixy/check/Check.h>

#include "exact_sum.h"
#include "product_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The factors of the products of output (row, column) of two matrices, for
// combine_fused_chains.
template <class T>
class MatrixFactors {
    Matrix<T> const& left_;
    Matrix<T> const& right_;
    std::size_t row_ = 0;
    std::size_t column_ = 0;

public:
    MatrixFactors(Matrix<T> const& left CRUCIBLE_LIFETIMEBOUND, Matrix<T> const& right CRUCIBLE_LIFETIMEBOUND,
                  std::size_t row, std::size_t column) noexcept
        : left_{left}, right_{right}, row_{row}, column_{column} {}
    MatrixFactors(Matrix<T> const&&, Matrix<T> const&, std::size_t, std::size_t) = delete("the matrices outlive it");
    MatrixFactors(Matrix<T> const&, Matrix<T> const&&, std::size_t, std::size_t) = delete("the matrices outlive it");
    MatrixFactors(Matrix<T> const&&, Matrix<T> const&&, std::size_t, std::size_t) = delete("the matrices outlive it");

    [[nodiscard]] T left(std::size_t inner) const noexcept { return left_.at(row_, inner); }
    [[nodiscard]] T right(std::size_t inner) const noexcept { return right_.at(inner, column_); }
};

// The operations of the fused chains with the exact fma of test/exact_sum.h.
struct ExactFusedOperations {
    template <class T>
    [[nodiscard]] T multiply(T left, T right) const noexcept {
        return left * right;
    }
    template <class T>
    [[nodiscard]] T fuse(T left, T right, T addend) const noexcept {
        return exact_fma(left, right, addend);
    }
    template <class T>
    [[nodiscard]] T add(T left, T right) const noexcept {
        return left + right;
    }
};

// The model of output (row, column) of the product of left and right in fused
// chains.
template <class T>
[[nodiscard]] T model_fused_product(Matrix<T> const& left, Matrix<T> const& right, std::size_t row,
                                    std::size_t column) noexcept {
    std::size_t const depth = left.shape.columns;
    if (depth == 0) return T{};
    MatrixFactors<T> const factors{left, right, row, column};
    ExactFusedOperations operations{};
    return canonical_output(::fixy::combine_fused_chains<T>(factors, depth, operations));
}

// Checks one output against the bound of the fused chains: the steps of the
// longest chain and the adds of the tree of the chains round one time each, and
// each of the depth steps can underflow.
template <class T>
void check_fused_bound(::fixy::TestRunnerCtx const& test, Matrix<T> const& left, Matrix<T> const& right,
                       std::size_t row, std::size_t column, T computed, BoundRecord& record) noexcept {
    std::size_t const depth = left.shape.columns;
    std::size_t const steps = depth < 16 ? depth : 16;
    std::size_t const roundings = steps + depth_of((depth + 15) / 16);
    std::size_t const stated = ::fixy::narrow<std::size_t>(::fixy::count_fused_chain_roundings(depth))
                                   .expect("a count of roundings is not negative");
    CRUCIBLE_TEST_ASSERT(test, stated == roundings);
    auto const [exact, magnitude] = exact_product(left, right, row, column);
    check_bound_of_terms(test, exact, magnitude, BoundTerms{roundings, depth}, computed, record);
}

// The lane counts of a test of the rule that the lanes change no bit.
enum class FusedLanes : std::uint8_t {
    Native = 0,
    Two = 2,
    Four = 4,
    Eight = 8,
    Sixteen = 16,
};

inline constexpr ::fixy::FixedArray<FusedLanes, 5> kFusedLanes{FusedLanes::Native, FusedLanes::Two, FusedLanes::Four,
                                                               FusedLanes::Eight, FusedLanes::Sixteen};

namespace {

using FusedResult = ::fixy::Result<::fixy::Unit, ::fixy::ProductError>;

// The product into the unique view target, with the lanes of the count.
template <class T, class Target>
[[nodiscard]] FusedResult multiply_fused_with_lanes(Target& target, ::fixy::LeftFactorOf<T> const& left,
                                                    ::fixy::RightFactorOf<T> const& right, FusedLanes lanes) noexcept {
    switch (lanes) {
        case FusedLanes::Native:
            return ::fixy::multiply_by_fused_chains(target, left, right);
        case FusedLanes::Two:
            return ::fixy::multiply_by_fused_chains_in_lanes<2>(target, left, right);
        case FusedLanes::Four:
            return ::fixy::multiply_by_fused_chains_in_lanes<4>(target, left, right);
        case FusedLanes::Eight:
            return ::fixy::multiply_by_fused_chains_in_lanes<8>(target, left, right);
        case FusedLanes::Sixteen:
            return ::fixy::multiply_by_fused_chains_in_lanes<16>(target, left, right);
        default:
            ::fixy::unreachable();
    }
}

// Gives the matrix out as a unique view to body, and gives back its result.
// The matrix out keeps its NaNs outside the matrix, so a write past an output
// shows.
template <class T, class Body>
[[nodiscard]] FusedResult with_target(Matrix<T>& out, Body const& body) noexcept {
    ::fixy::FixedArray<std::size_t, 2> const sizes{out.shape.rows, out.shape.columns};
    ::fixy::FixedArray<std::size_t, 2> const strides{out.place.row_stride, out.place.column_stride};
    std::size_t const offset = out.place.offset;
    auto [result, back] = ::fixy::with_mut(std::move(out.values), [&sizes, &strides, offset, &body](auto run) noexcept {
        auto target = ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), offset)
                          .expect("the output fits its array");
        return body(target);
    });
    out.values = std::move(back);
    return result;
}

// The product of left and right in fused chains into out, with the lanes of
// the count.
template <class T>
[[nodiscard]] FusedResult multiply_fused_into(Matrix<T>& out, ::fixy::StridedView<T const, 2> left,
                                              ::fixy::StridedView<T const, 2> right, FusedLanes lanes) noexcept {
    return with_target(out, [left, right, lanes](auto& target) noexcept {
        return multiply_fused_with_lanes<T>(target, ::fixy::side_as<::fixy::side::LeftFactor>(left),
                                            ::fixy::side_as<::fixy::side::RightFactor>(right), lanes);
    });
}

// The depths at the edges of the chains and of the tree of the chains: one
// chain with a short tail and full, two chains and three, and a power of two of
// chains with one product before it and after it.
inline constexpr ::fixy::FixedArray<std::size_t, 16> kEdgeDepths{1,  2,  15, 16, 17,  31,  32,  33,
                                                                 47, 48, 49, 64, 255, 256, 257, 1025};

}  // namespace

}  // namespace crucible::test
