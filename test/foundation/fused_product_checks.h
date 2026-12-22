#pragma once

// The checks of test_core_fused_product for one element type:
//   - each output has the bits of the model, for the row path and the scalar
//     path, each layout of the three views, each count of lanes, each small
//     size, and the depths at the edges of the chains and of the tree
//   - each output is inside the a priori bound of the order against the exact
//     sum, on drawn values, on products that underflow and on cancellations
//   - the zeros, the infinities and the NaNs in one chain, in two chains and in
//     the tail of the last chain, and a product that overflows
// The model is the text of the order with an exact fma
// (test/fused_product_rig.h).  The tree of the rounded products is the control:
// it gives different bits on the drawn values, and a different result for a
// product that overflows in a later step of a chain.
//
// The checks of one type hold more than half a megabyte of machine code, so
// each type has a unit of its own: test_core_fused_product.cpp has the floats,
// and fused_product_unit_double.cpp has the doubles.  Each name is in an unnamed
// namespace, as the calls of the rig are, so each unit keeps its own body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Reductions.h>
#include <fixy/check/Check.h>

#include "../exact_sum.h"
#include "../fused_product_rig.h"
#include "../product_rig.h"
#include "philox_stream.h"

#include <cstddef>
#include <cstdint>

namespace crucible::test {

// The checks of the doubles (fused_product_unit_double.cpp).
void check_the_fused_products_of_doubles();

namespace {

// The layout of a draw.
[[nodiscard]] Layout draw_layout(PhiloxStream& stream) noexcept {
    return ::fixy::narrow<std::uint8_t>(stream.below(kLayouts))
        .and_then([](std::uint8_t drawn) noexcept { return ::fixy::enum_from<Layout>(drawn); })
        .expect("a draw below the count of the layouts");
}

// The outputs of a product by the model of the fused chains, row by row.
template <class T>
[[nodiscard]] Matrix<T> model_matrix(Matrix<T> const& left, Matrix<T> const& right) noexcept {
    Matrix<T> model = make_matrix<T>(MatrixShape{left.shape.rows, right.shape.columns}, Layout::RowMajor, 0);
    edit_matrix(model, [&left, &right](std::size_t row, std::size_t column, T& value) noexcept {
        value = model_fused_product(left, right, row, column);
    });
    return model;
}

// True when each output of out has the bits of model, and each slot of the
// array outside the matrix keeps its NaN.
template <class T>
[[nodiscard]] bool has_bits_of(Matrix<T> const& out, Matrix<T> const& model) noexcept {
    for (std::size_t row = 0; row < out.shape.rows; ++row) {
        for (std::size_t column = 0; column < out.shape.columns; ++column) {
            if (bits_of_float(out.at(row, column)) != bits_of_float(model.at(row, column))) return false;
        }
    }
    std::size_t outside = 0;
    for (T const value : out.values) {
        if (bits_of_float(value) == bits_of_float(-::fixy::quiet_nan_of<T>)) ++outside;
    }
    return outside + out.shape.rows * out.shape.columns == out.values.size();
}

// The product of left and right by the tree of the rounded products.
template <class T>
[[nodiscard]] Matrix<T> multiply_by_the_tree(::fixy::TestRunnerCtx const& test, Matrix<T> const& left,
                                             Matrix<T> const& right) noexcept {
    Matrix<T> out = make_matrix<T>(MatrixShape{left.shape.rows, right.shape.columns}, Layout::RowMajor, 0);
    CRUCIBLE_TEST_ASSERT(test, with_target(out, [&left, &right](auto& target) noexcept {
                                   return ::fixy::multiply_by_tree(
                                       target, ::fixy::side_as<::fixy::side::LeftFactor>(left.view()),
                                       ::fixy::side_as<::fixy::side::RightFactor>(right.view()));
                               }).is_ok());
    return out;
}

// One drawn product: the sizes, the three layouts and the values.  Each output
// has the bits of the model for each count of lanes.  Gives the count of the
// outputs whose tree of rounded products has different bits.
template <class T>
[[nodiscard]] std::size_t check_drawn_product(::fixy::TestRunnerCtx const& test, PhiloxStream& stream,
                                              MatrixShape shape, std::size_t depth) noexcept {
    Matrix<T> left = make_matrix<T>(MatrixShape{shape.rows, depth}, draw_layout(stream), stream.below(3));
    Matrix<T> right = make_matrix<T>(MatrixShape{depth, shape.columns}, draw_layout(stream), stream.below(3));
    fill_matrix(left, stream, 12);
    fill_matrix(right, stream, 12);
    Matrix<T> const model = model_matrix(left, right);
    Layout const out_layout = draw_layout(stream);
    for (FusedLanes const lanes : kFusedLanes) {
        Matrix<T> out = make_matrix<T>(shape, out_layout, 1);
        CRUCIBLE_TEST_ASSERT(test, multiply_fused_into(out, left.view(), right.view(), lanes).is_ok());
        CRUCIBLE_TEST_ASSERT(test, has_bits_of(out, model));
    }
    Matrix<T> const tree = multiply_by_the_tree(test, left, right);
    std::size_t differ = 0;
    for (std::size_t row = 0; row < shape.rows; ++row) {
        for (std::size_t column = 0; column < shape.columns; ++column) {
            if (bits_of_float(tree.at(row, column)) != bits_of_float(model.at(row, column))) ++differ;
        }
    }
    return differ;
}

// The small sizes on each axis, and the depths at the edges of the chains and
// of the tree of the chains, against the model.
template <class T>
void test_products_have_the_bits_of_the_model(::fixy::TestRunnerCtx const& test) {
    PhiloxStream stream{0x9D0C000000000011u};
    std::size_t cases = 0;
    std::size_t differ = 0;
    for (std::size_t rows = 0; rows <= 2; ++rows) {
        for (std::size_t columns = 0; columns <= 18; ++columns) {
            for (std::size_t depth = 0; depth <= 20; ++depth) {
                differ += check_drawn_product<T>(test, stream, MatrixShape{rows, columns}, depth);
                ++cases;
            }
        }
    }
    for (std::size_t const depth : kEdgeDepths) {
        for (std::size_t round = 0; round < 4; ++round) {
            differ +=
                check_drawn_product<T>(test, stream, MatrixShape{1 + stream.below(3), 1 + stream.below(20)}, depth);
            ++cases;
        }
    }
    CRUCIBLE_TEST_ASSERT(test, differ > 0);
    ::fixy::check::pass(test,
                        "test_core_fused_product: {} drawn products of {} bytes in each layout and each count of "
                        "lanes have the bits of the model, and the tree differs at {} outputs\n",
                        cases, sizeof(T), differ);
}

// The kinds of the terms of the test of the bound.
enum class TermKind : std::uint8_t {
    // Exponents in a wide range, and no partial sum that overflows.
    Wide = 0,
    // Products near and below the smallest subnormal value.
    Underflow = 1,
    // Each odd product cancels the product before it.
    Cancel = 2,
};

inline constexpr ::fixy::FixedArray<TermKind, 3> kTermKinds{TermKind::Wide, TermKind::Underflow, TermKind::Cancel};

// The outputs are inside the a priori bound against the exact sum, at each edge
// depth and at drawn depths to 2000.
template <class T>
void test_products_are_inside_the_bound(::fixy::TestRunnerCtx const& test) {
    PhiloxStream stream{0x9D0C000000000012u};
    BoundRecord record{};
    constexpr bool is_float = sizeof(T) == sizeof(float);
    T const small = is_float ? static_cast<T>(0x1p-75) : static_cast<T>(0x1p-537);
    for (std::size_t round = 0; round < 90; ++round) {
        std::size_t const depth = round < 48
                                    ? *kEdgeDepths.get(round % 16).expect("a round below the count of the edge depths")
                                    : 1 + stream.below(round < 70 ? 64 : 2000);
        TermKind const kind = *kTermKinds.get(round % 3).expect("a round below the count of the kinds");
        std::uint64_t const spread = kind == TermKind::Underflow ? 2 : is_float ? 50 : 400;
        T const scale = kind == TermKind::Underflow ? small : T{1};
        Matrix<T> left = make_matrix<T>(MatrixShape{2, depth}, draw_layout(stream), 0);
        Matrix<T> right = make_matrix<T>(MatrixShape{depth, 9}, draw_layout(stream), 0);
        // A product of the kind Cancel has the left factor of the product before
        // it with the other sign, and the same right factor.  Each draw comes from
        // the pair of the position, so the two factors need no earlier element.
        std::uint64_t const seed = stream.next_wide();
        auto const draw_at = [seed, spread, scale](std::size_t line, std::size_t inner) noexcept {
            PhiloxStream own{seed + 0x10001u * line + 7919u * inner};
            return draw_spread_value<T>(own, spread) * scale;
        };
        edit_matrix(left, [&](std::size_t row, std::size_t inner, T& value) noexcept {
            bool const is_twin = kind == TermKind::Cancel && inner % 2 == 1;
            value = is_twin ? -draw_at(row, inner - 1) : draw_at(row, inner);
        });
        edit_matrix(right, [&](std::size_t inner, std::size_t column, T& value) noexcept {
            bool const is_twin = kind == TermKind::Cancel && inner % 2 == 1;
            value = draw_at(100 + column, is_twin ? inner - 1 : inner);
        });
        Matrix<T> out = make_matrix<T>(MatrixShape{2, 9}, draw_layout(stream), 0);
        CRUCIBLE_TEST_ASSERT(test, multiply_fused_into(out, left.view(), right.view(), FusedLanes::Native).is_ok());
        for (std::size_t row = 0; row < 2; ++row) {
            for (std::size_t column = 0; column < 9; ++column) {
                check_fused_bound(test, left, right, row, column, out.at(row, column), record);
            }
        }
    }
    ::fixy::check::pass(test,
                        "test_core_fused_product: {} outputs of {} bytes are inside the bound, the largest error is "
                        "{} of the bound\n",
                        record.outputs, sizeof(T), record.largest_ratio);
}

// The count of the terms of a hard case: two full chains and a tail of five.
constexpr std::size_t kTerms = 37;

template <class T>
using Terms = ::fixy::FixedArray<T, kTerms>;

// The output of the terms firsts[k] * seconds[k].  Each count of lanes gives it
// on the row path, in each of five columns, and on the scalar path.
template <class T>
[[nodiscard]] T fused_sum_of(::fixy::TestRunnerCtx const& test, Terms<T> const& firsts,
                             Terms<T> const& seconds) noexcept {
    Matrix<T> left = make_matrix<T>(MatrixShape{1, kTerms}, Layout::RowMajor, 0);
    Matrix<T> right = make_matrix<T>(MatrixShape{kTerms, 5}, Layout::RowMajor, 0);
    edit_matrix(left, [&firsts](std::size_t, std::size_t inner, T& value) noexcept {
        value = *firsts.get(inner).expect("a position below the count of the terms");
    });
    edit_matrix(right, [&seconds](std::size_t inner, std::size_t, T& value) noexcept {
        value = *seconds.get(inner).expect("a position below the count of the terms");
    });
    T const model = model_fused_product(left, right, 0, 0);
    for (Layout const layout : ::fixy::FixedArray<Layout, 2>{Layout::RowMajor, Layout::Spread}) {
        for (FusedLanes const lanes : kFusedLanes) {
            Matrix<T> out = make_matrix<T>(MatrixShape{1, 5}, layout, 0);
            CRUCIBLE_TEST_ASSERT(test, multiply_fused_into(out, left.view(), right.view(), lanes).is_ok());
            for (std::size_t column = 0; column < 5; ++column) {
                CRUCIBLE_TEST_ASSERT(test, bits_of_float(out.at(0, column)) == bits_of_float(model));
            }
        }
    }
    return model;
}

// The same terms by the tree of the rounded products.
template <class T>
[[nodiscard]] T tree_sum_of(Terms<T> const& firsts, Terms<T> const& seconds) noexcept {
    return ::fixy::sum_products_by_tree(::fixy::View<T const>{firsts.view()}, ::fixy::View<T const>{seconds.view()})
        .expect("the two runs hold one count");
}

template <class T>
[[nodiscard]] bool is_same(T left, T right) noexcept {
    return bits_of_float(left) == bits_of_float(right);
}

// The zeros, the infinities and the NaNs in one chain, in two chains and in the
// tail.
template <class T>
void test_the_special_values(::fixy::TestRunnerCtx const& test) {
    T const zero = T{0};
    T const one = T{1};
    T const infinity = ::fixy::infinity_of<T>;
    T const canonical = ::fixy::quiet_nan_of<T>;
    Terms<T> ones{};
    ones.fill(one);

    // A product of -0 in each term gives -0: no +0 starts a chain, and the tail
    // has no padding.  One term of +0 gives +0.
    Terms<T> zeros{};
    zeros.fill(-zero);
    CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, zeros, ones), -zero));
    zeros.set(::fixy::index<33>(), zero);
    CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, zeros, ones), zero));

    // An infinity gives itself from a first step, a later step and the tail.
    for (std::size_t const position : ::fixy::FixedArray<std::size_t, 3>{0, 7, 36}) {
        Terms<T> single = ones;
        single.set(::fixy::Index<kTerms>::check(position).expect("a position below the count"), -infinity);
        CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, single, ones), -infinity));
    }
    // An infinity and its opposite give the canonical NaN: in one chain, in two
    // chains, and in the first step and the tail.
    for (std::size_t const position : ::fixy::FixedArray<std::size_t, 3>{9, 20, 36}) {
        Terms<T> opposite = ones;
        opposite.set(::fixy::index<3>(), infinity);
        opposite.set(::fixy::Index<kTerms>::check(position).expect("a position below the count"), -infinity);
        CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, opposite, ones), canonical));
        CRUCIBLE_TEST_ASSERT(test, is_same(tree_sum_of(opposite, ones), canonical));
    }
    // A product of an infinity and a zero is a NaN, in a first step and in a
    // later step.
    for (std::size_t const position : ::fixy::FixedArray<std::size_t, 2>{16, 17}) {
        auto const slot = ::fixy::Index<kTerms>::check(position).expect("a position below the count");
        Terms<T> infinite = ones;
        Terms<T> with_zero = ones;
        infinite.set(slot, infinity);
        with_zero.set(slot, zero);
        CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, infinite, with_zero), canonical));
    }
    // A NaN of a sign and a signaling NaN give the canonical NaN, from a first
    // step, a later step and the tail.
    for (std::size_t const position : ::fixy::FixedArray<std::size_t, 4>{0, 5, 32, 36}) {
        auto const slot = ::fixy::Index<kTerms>::check(position).expect("a position below the count");
        for (T const nan : ::fixy::FixedArray<T, 2>{-canonical, ::fixy::signaling_nan_of<T>}) {
            Terms<T> with_nan = ones;
            with_nan.set(slot, nan);
            CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, with_nan, ones), canonical));
            CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, ones, with_nan), canonical));
        }
    }
    ::fixy::check::pass(test,
                        "test_core_fused_product: the zeros, the infinities and the NaNs of {} bytes give their "
                        "stated bits in one chain, in two chains and in the tail\n",
                        sizeof(T));
}

// A product above the largest value.  In a later step of a chain it is exact,
// so the largest value of the opposite sign brings the sum back.  In a first
// step it rounds to an infinity, as each product of the tree does.
template <class T>
void test_a_product_that_overflows(::fixy::TestRunnerCtx const& test) {
    constexpr bool is_float = sizeof(T) == sizeof(float);
    T const root = is_float ? static_cast<T>(0x1p64) : static_cast<T>(0x1p512);
    // The largest value is 2^128 - 2^104 for a float and 2^1024 - 2^971 for a
    // double, so root * root less the largest value is one unit of its last bit.
    T const unit = is_float ? static_cast<T>(0x1p104) : static_cast<T>(0x1p971);
    T const infinity = ::fixy::infinity_of<T>;
    Terms<T> firsts{};
    Terms<T> seconds{};
    firsts.set(::fixy::index<0>(), -::fixy::max_of<T>);
    seconds.set(::fixy::index<0>(), T{1});
    firsts.set(::fixy::index<1>(), root);
    seconds.set(::fixy::index<1>(), root);
    CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, firsts, seconds), unit));
    CRUCIBLE_TEST_ASSERT(test, is_same(tree_sum_of(firsts, seconds), infinity));

    // The same two products with the large one in the first step.
    Terms<T> swapped_firsts{};
    Terms<T> swapped_seconds{};
    swapped_firsts.set(::fixy::index<0>(), root);
    swapped_seconds.set(::fixy::index<0>(), root);
    swapped_firsts.set(::fixy::index<1>(), -::fixy::max_of<T>);
    swapped_seconds.set(::fixy::index<1>(), T{1});
    CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, swapped_firsts, swapped_seconds), infinity));

    // The large product in the first step of the second chain.
    Terms<T> later_firsts{};
    Terms<T> later_seconds{};
    later_firsts.set(::fixy::index<0>(), -::fixy::max_of<T>);
    later_seconds.set(::fixy::index<0>(), T{1});
    later_firsts.set(::fixy::index<16>(), root);
    later_seconds.set(::fixy::index<16>(), root);
    CRUCIBLE_TEST_ASSERT(test, is_same(fused_sum_of(test, later_firsts, later_seconds), infinity));
    ::fixy::check::pass(test,
                        "test_core_fused_product: a product of {} bytes that overflows is exact in a later step of a "
                        "chain, and an infinity in a first step and in the tree\n",
                        sizeof(T));
}

// Each check of this header for the elements T.
template <class T>
void check_the_fused_products(::fixy::TestRunnerCtx const& test) {
    test_products_have_the_bits_of_the_model<T>(test);
    test_products_are_inside_the_bound<T>(test);
    test_the_special_values<T>(test);
    test_a_product_that_overflows<T>(test);
}

}  // namespace

}  // namespace crucible::test
