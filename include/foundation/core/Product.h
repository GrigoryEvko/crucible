#pragma once

// The products of the Region family: the dot product, the matrix product of
// two strided views in two orders, and the sum of the runs of a strided view,
// each in one stated order.  The result has the same bits for each thread
// count, each split of the output into parts, each count of SIMD lanes and
// each host, in the mode of the base (foundation/core/FpMode.h).
//
//   multiply_by_fused_chains(out, side_as<side::LeftFactor>(a),
//                            side_as<side::RightFactor>(b))
//                       the matrix product of the views a of the sizes [M, K]
//                       and b of the sizes [K, N] into the unique view out of
//                       the sizes [M, N]: out[m, n] is the tree of the fused
//                       chains over k of a[m, k] * b[k, n]
//   combine_fused_chains<Value>(factors, K, operations)
//                       the text of that order for one output, on each type of
//                       value: a float, a vector of outputs, or a symbol of a
//                       proof
//   sum_products_by_tree(left, right)
//                       the tree sum of the products left[i] * right[i] of
//                       two Views, or LengthMismatch when their counts
//                       differ.  The two arguments can swap with no change of
//                       a bit, because each product commutes
//   sum_product_grains_by_tree(range)
//                       the tree sum of the products of each grain of a range
//                       of mint_product_grain_range of
//                       foundation/core/Reduce.h, for a parallel dot product
//   multiply_by_tree(out, side_as<side::LeftFactor>(a),
//                    side_as<side::RightFactor>(b))
//                       the matrix product of the views a of the sizes [M, K]
//                       and b of the sizes [K, N] into the unique view out of
//                       the sizes [M, N]: out[m, n] is the tree over k of
//                       a[m, k] * b[k, n]
//   sum_strided_runs_by_tree(out, runs)
//                       the tree sum of the R runs of a view of the sizes
//                       [R, N], element by element, into the unique view out
//                       of the size N: out[n] is the tree over r of
//                       runs[r, n]
//   sum_products_by_tree_in_lanes<L>, multiply_by_tree_in_lanes<L>,
//   multiply_by_fused_chains_in_lanes<L> and
//   sum_strided_runs_by_tree_in_lanes<L>
//                       the same forms with L lanes in each vector, for a test
//                       of the rule that the lanes change no bit
// The factors take the roles side::LeftFactor and side::RightFactor of
// foundation/core/Side.h, so the two factors of a call cannot swap.  Each
// factor is a view of const elements.
//
// Choice of the order of a matrix product
//   Take the fused chains for speed: one fma does the work of a multiply and
//   an add, and a chain holds its sum in one register for 16 steps.  Take the
//   tree for the smaller proven bound: at K = 1024 it holds 11 roundings on
//   its longest path, and the fused chains hold 22.  The errors that a
//   measurement finds are of one size for the two orders.  The two orders give
//   different bits, so a caller states its order one time and keeps it.
//   A dot product of two runs has the tree only.  Its products are consecutive
//   over k, so a vector holds steps of one chain, which wait for each other.
//   The chains would need a transpose of each block of the two runs, and that
//   form is not faster than the tree.
//
// Order of the fused chains
//   The products of one output divide over k = 0 to K - 1 into chains of
//   fused_chain_length = 16 products, and the last chain holds the products
//   that remain.  The first step of a chain is the product a[m, k] * b[k, n],
//   which rounds alone.  Each later step is fma(a[m, k], b[k, n], sum), with
//   one round.  The chains combine by the tree of the order of
//   foundation/core/Reduce.h, and the chain of the lower k is the left operand
//   of the add.  A K of at most 16 is one chain and no add.  The length is a
//   constant of the order, so no caller can give a different one.
//   No +0 starts a chain and no chain has a padding, so a product of -0 is an
//   output of -0.  A depth K of zero gives +0 at each output.
//   combine_fused_chains is the one text of this order.  Each path of the
//   library runs it, and the model of the tests, the net of the order and the
//   proof of the machine code read it.
//
// Order of the tree
//   Each product a[m, k] * b[k, n] rounds alone, and the build contracts no
//   multiply and add (-ffp-contract=off).  The products of one output combine
//   by the tree of the order of foundation/core/Reduce.h over k = 0 to K - 1:
//   a run splits at the largest power of two below its count, and the part of
//   the lower k is the left operand of the add.  The tree of 3 products is
//   (p0 + p1) + p2.  No initial value enters the tree, so a product of -0 is
//   an output of -0.  A depth K of zero gives +0 at each output.  A sum of
//   runs combines runs[r, n] by the same tree over r, and no run gives +0.
//
// Paths
//   Each output takes one of three paths.  Each path computes the nodes of
//   the tree and no other sum, so each path gives the bits of the tree:
//     Dot     a has a stride of one on k, and b has a stride of one on k.  The
//             two runs of each output are a dot product, as in
//             sum_products_by_tree: L consecutive products fill one vector,
//             and the merges of the even and the odd lanes compute the nodes
//             of the tree (the lanes of Reduce.h)
//     Row     b and out have a stride of one on n.  The L outputs of one
//             vector are the L lanes, and each lane holds the tree of its own
//             output: each leaf is a[m, k] in each lane times the L elements
//             of b at k.  The last vector of a row takes a prefix load and a
//             prefix store of the outputs that remain
//     Scalar  each other layout: the tree of each output with the strides
//   A sum of runs has the same three paths: each run of one output is
//   consecutive (the tree sum of Reduce.h), the outputs are consecutive (one
//   lane for each output), or the scalar tree.  The fused chains have the row
//   path, where each lane holds the chains of its own output, and the scalar
//   path for each other layout.  So the path, the lanes, a split of the output
//   and the target change no bit.  A test compares each path and each count of
//   lanes with a scalar model of the order.
//
// Error bound
//   With the round to nearest of IEEE 754, the unit roundoff u (2^-24 for
//   float and 2^-53 for double), gamma(j) = j * u / (1 - j * u), and the depth
//   d = count_tree_depth(K), the computed output c' of the exact sum c of the
//   products holds
//     |c' - c| <= gamma(d + 1) * sum_k |a[m, k] * b[k, n]|
//                 + (1 + gamma(d)) * K * eta
//   with eta the largest error of a product that underflows: 2^-150 for float
//   and 2^-1075 for double.  A product rounds one time, and each add on the
//   path from a product to the root rounds one time.  An add with a
//   subnormal result is exact, so an add adds no term for an underflow.  The
//   bound needs d * u < 1 and no partial sum that overflows (Higham, Accuracy
//   and Stability of Numerical Algorithms, second edition, sections 2.2, 3.1
//   and 4.2).  A sum of runs has no product, so |c' - c| <= gamma(d) * sum_r
//   |runs[r, n]| with d = count_tree_depth(R).
//
//   For the fused chains, let D = count_fused_chain_roundings(K) =
//   min(K, 16) + count_tree_depth(ceil(K / 16)).  The computed output holds
//     |c' - c| <= gamma(D) * sum_k |a[m, k] * b[k, n]|
//                 + (1 + gamma(D - 1)) * K * eta
//   The first product of a full chain is on the longest path: it rounds alone,
//   and 15 fma and the adds of the tree round it again.  An fma forms its
//   product exactly, and its one round can lose the bits of a subnormal
//   result, so each of the K steps can add one eta.  The bound needs D * u < 1
//   and no step that overflows.
//
// Values outside the bound
//   A NaN, an infinity or an overflow of a partial sum gives a NaN or an
//   infinity.  Each output that is a NaN is the canonical NaN quiet_nan_of<T>
//   of foundation/core/Number.h, as for the sums of Reduce.h, so no payload
//   and no order of the operands of a target reaches an output.  Each other
//   output keeps the bits of its order.
//   The two orders overflow at different places.  A product above the largest
//   value is an infinity in each leaf of the tree and in the first step of a
//   chain.  In a later step of a chain it is exact, so a sum of the opposite
//   sign can bring the result back below the largest value.
//
// Aliases
//   The output must share no element with an input, because a write of one
//   output would change a later read.  Else a call gives OutputOverlapsInput
//   and writes nothing.  The check compares the address ranges of the views
//   as integers, so two views of different objects make no undefined compare
//   of pointers.  Two ranges that touch count as shared, also when the two
//   views interleave and share no element.
//
// Costs
//   The row path makes one broadcast, one load, one multiply and one add for
//   each leaf of a vector of L outputs, with about K / 2 calls of the tree
//   for each vector.  The dot path makes two loads, one multiply and about
//   two shuffles and one add for each vector of L products.  The row path of
//   the fused chains makes one broadcast, one load and one fma for each k of a
//   vector of L outputs, and each fma waits for the one before it.  A target
//   with no fma instruction, such as x86-64 and x86-64-v2, runs the forms of
//   foundation/core/Float.h in its place: the same bits, at a much larger
//   cost.  No operation allocates.
//
// Target
//   Each form reads the vector width of the target, so the forms and their
//   SIMD helpers are in the inline namespace CRUCIBLE_SIMD_TARGET (the target
//   namespace of foundation/Platform.h).  The roles, the error type, the
//   scalar tree and the text of the fused chains read no target, and they stay
//   outside it.  The operations that a path gives to that text are inside it,
//   so each level has its own instance of the text.

#include <foundation/Simd.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Float.h>
#include <foundation/core/Number.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Region.h>
#include <foundation/core/Side.h>
#include <foundation/core/Strided.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The roles of the two factors of a matrix product (foundation/core/Side.h).
namespace side {

// The left factor: a view of the sizes [M, K].
struct LeftFactor final {};

// The right factor: a view of the sizes [K, N].
struct RightFactor final {};

}  // namespace side

// The factors of a matrix product of elements T: views of const elements of
// rank 2 in their roles.
template <class T>
using LeftFactorOf = Side<side::LeftFactor, StridedView<T const, 2>>;
template <class T>
using RightFactorOf = Side<side::RightFactor, StridedView<T const, 2>>;

// The error of a matrix product and of a sum of runs.
enum class ProductError : std::uint8_t {
    // The sizes of the views do not agree.
    ShapeMismatch = 0,
    // The output shares an element with an input (the aliases).
    OutputOverlapsInput = 1,
};

// The count of the products of one fused chain.  It is a part of the order, so
// a change of it changes the bits of each output with more than 16 products.
inline constexpr std::size_t fused_chain_length = 16;

// The chains of depth products: each chain but the last one is full.
[[nodiscard]] constexpr std::size_t count_fused_chains(std::size_t depth) noexcept {
    return depth / fused_chain_length + (depth % fused_chain_length != 0 ? 1 : 0);
}

// The roundings on the longest path from a product to the output of depth
// products in fused chains: the steps of the first chain and the depth of the
// tree of the chains.  The error bound reads it.  A chain has at most 16 steps,
// so the narrow count of the steps is exact.
[[nodiscard]] constexpr int count_fused_chain_roundings(std::size_t depth) noexcept {
    std::size_t const steps = depth < fused_chain_length ? depth : fused_chain_length;
    return wrapping_narrow<int>(steps) + count_tree_depth(count_fused_chains(depth));
}

// The factors of the products of one output on the type Value: left(k) and
// right(k) give the two factors of the product k.
template <class Factors, class Value>
concept ProductFactors = requires(Factors const& factors, std::size_t position) {
    { factors.left(position) } noexcept -> std::same_as<Value>;
    { factors.right(position) } noexcept -> std::same_as<Value>;
};

// The operations of an output in fused chains on the type Value: a product
// with one round, left * right + addend with one round, and an add with one
// round.
template <class Operations, class Value>
concept FusedChainOperations =
    requires(Operations& operations, Value const& left, Value const& right, Value const& addend) {
        { operations.multiply(left, right) } noexcept -> std::same_as<Value>;
        { operations.fuse(left, right, addend) } noexcept -> std::same_as<Value>;
        { operations.add(left, right) } noexcept -> std::same_as<Value>;
    };

namespace detail {

// The chains of an output as the leaves of a tree: leaf i is chain i.
template <class Value, class Factors, class Operations>
struct FusedChainLeaves {
    Factors const* factors = nullptr;
    Operations* operations = nullptr;
    std::size_t depth = 0;

    [[nodiscard]] constexpr Value operator()(std::size_t chain) const noexcept {
        std::size_t const first = chain * fused_chain_length;
        std::size_t const rest = depth - first;
        std::size_t const count = rest < fused_chain_length ? rest : fused_chain_length;
        Value sum = operations->multiply(factors->left(first), factors->right(first));
        for (std::size_t step = 1; step < count; ++step) {
            sum = operations->fuse(factors->left(first + step), factors->right(first + step), sum);
        }
        return sum;
    }
};

// The add of the tree of the chains.
template <class Operations>
struct FusedChainAdd {
    Operations* operations = nullptr;

    template <class Value>
    [[nodiscard]] CRUCIBLE_INLINE constexpr Value operator()(Value const& left, Value const& right) const noexcept {
        return operations->add(left, right);
    }
};

}  // namespace detail

// One output of depth products by the order of the fused chains, for a depth
// of at least one: the one text of that order.  The result keeps the NaN of
// its operations, so an output takes the canonical step after it.  Complexity:
// O(depth) operations.
template <class Value, class Factors, class Operations>
    requires ProductFactors<Factors, Value> && FusedChainOperations<Operations, Value>
[[nodiscard]] constexpr Value combine_fused_chains(Factors const& factors, std::size_t depth,
                                                   Operations& operations) noexcept {
    CRUCIBLE_PRE(depth != 0);
    using Chains = detail::FusedChainLeaves<Value, Factors, Operations>;
    Chains const chains{&factors, &operations, depth};
    return detail::tree_of_leaves_<detail::TreeLeaves::Inline, Value>(detail::LeavesFrom<Chains>{&chains, 0},
                                                                      count_fused_chains(depth),
                                                                      detail::FusedChainAdd<Operations>{&operations});
}

namespace detail {

// The factors of the products of one output with a step for each factor, and
// the leaves of the scalar tree of those products: leaf i is left(i) * right(i).
template <class T>
struct ProductLeaves {
    T const* left_first = nullptr;
    T const* right_first = nullptr;
    std::size_t left_step = 0;
    std::size_t right_step = 0;

    [[nodiscard]] CRUCIBLE_INLINE T left(std::size_t position) const noexcept {
        return left_first[position * left_step];
    }
    [[nodiscard]] CRUCIBLE_INLINE T right(std::size_t position) const noexcept {
        return right_first[position * right_step];
    }
    [[nodiscard]] CRUCIBLE_INLINE T operator()(std::size_t leaf) const noexcept { return left(leaf) * right(leaf); }
};

// The leaves of a scalar tree of a run with a step: leaf i is first[i * step].
template <class T>
struct StepLeaves {
    T const* first = nullptr;
    std::size_t step = 0;

    [[nodiscard]] CRUCIBLE_INLINE T operator()(std::size_t leaf) const noexcept { return first[leaf * step]; }
};

// The tree of the count leaves of leaves from the leaf first, by the order,
// with the adds of a sum: the engine of foundation/core/Reduce.h over the
// cursor of the leaves.  Value is a scalar, or a vector whose lanes are
// independent trees.  The check file of this header compares the tree with
// the tree of reduce_by_tree for each count to 64, with an add that is
// neither associative nor commutative.
template <class Value, class Leaves>
[[nodiscard]] CRUCIBLE_INLINE constexpr Value sum_leaves_by_tree_(Leaves const& leaves, std::size_t first,
                                                                  std::size_t count) noexcept {
    return tree_of_leaves_<TreeLeaves::Inline, Value>(LeavesFrom<Leaves>{&leaves, first}, count, TreeAdd{});
}

// The loads of a vector of the row path: each lane, or the first lanes.
enum class LaneFill : std::uint8_t {
    Full = 0,
    Prefix = 1,
};

inline namespace CRUCIBLE_SIMD_TARGET {

// The load of the lanes of one vector of the row path from first.
template <class T, int Lanes, LaneFill Fill>
[[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> load_lanes_(T const* first, std::size_t active) noexcept {
    if constexpr (Fill == LaneFill::Full) {
        static_cast<void>(active);
        return simd::load<simd::vec<T, Lanes>>(BaseLayerRead{}, first);
    } else {
        return simd::load_prefix<simd::vec<T, Lanes>>(BaseLayerRead{}, first, active);
    }
}

// The factors of the products of the row path, one output in each lane, and
// the leaves of its tree: each lane of left(k) is the element of the left
// factor at k, lane j of right(k) is the element j of the right factor at k,
// for the active lanes, and leaf k is left(k) * right(k).
template <class T, int Lanes, LaneFill Fill>
struct ProductLaneLeaves {
    using Vector = simd::vec<T, Lanes>;

    T const* left_first = nullptr;
    T const* right_first = nullptr;
    std::size_t left_step = 0;
    std::size_t right_step = 0;
    std::size_t active = 0;

    [[nodiscard]] CRUCIBLE_INLINE Vector left(std::size_t position) const noexcept {
        return Vector{left_first[position * left_step]};
    }
    [[nodiscard]] CRUCIBLE_INLINE Vector right(std::size_t position) const noexcept {
        return load_lanes_<T, Lanes, Fill>(right_first + position * right_step, active);
    }
    [[nodiscard]] CRUCIBLE_INLINE Vector operator()(std::size_t leaf) const noexcept {
        return left(leaf) * right(leaf);
    }
};

// The operations of the fused chains on a float, and on a vector with one
// output in each lane.  The fma is the form of the target with no canonical
// step, because each output takes that step one time at its end.
struct TargetFusedOperations {
    template <Float T>
    [[nodiscard]] CRUCIBLE_INLINE T multiply(T left, T right) const noexcept {
        return left * right;
    }
    template <Float T>
    [[nodiscard]] CRUCIBLE_INLINE T fuse(T left, T right, T addend) const noexcept {
        return fma_of_target_(left, right, addend);
    }
    template <Float T>
    [[nodiscard]] CRUCIBLE_INLINE T add(T left, T right) const noexcept {
        return left + right;
    }

    template <class T, int Lanes>
    [[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> multiply(simd::vec<T, Lanes> left,
                                                               simd::vec<T, Lanes> right) const noexcept {
        return left * right;
    }
    template <class T, int Lanes>
    [[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> fuse(simd::vec<T, Lanes> left, simd::vec<T, Lanes> right,
                                                           simd::vec<T, Lanes> addend) const noexcept {
        return simd::vec<T, Lanes>{[&]<int Lane>(std::integral_constant<int, Lane>) noexcept {
            constexpr auto lane = index<static_cast<std::size_t>(Lane)>();
            return fma_of_target_(left[lane], right[lane], addend[lane]);
        }};
    }
    template <class T, int Lanes>
    [[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> add(simd::vec<T, Lanes> left,
                                                          simd::vec<T, Lanes> right) const noexcept {
        return left + right;
    }
};

// The two orders of an output of a matrix product: combine gives the output of
// the products of the factors of leaves, on a float or on a vector with one
// output in each lane, for a depth of at least one.
struct TreeOrder final {
    template <class Value, class Leaves>
    [[nodiscard]] CRUCIBLE_INLINE static Value combine(Leaves const& leaves, std::size_t depth) noexcept {
        return sum_leaves_by_tree_<Value>(leaves, 0, depth);
    }
};
struct FusedChainOrder final {
    template <class Value, class Leaves>
    [[nodiscard]] CRUCIBLE_INLINE static Value combine(Leaves const& leaves, std::size_t depth) noexcept {
        TargetFusedOperations operations{};
        return combine_fused_chains<Value>(leaves, depth, operations);
    }
};

// The leaves of the row path of a sum of runs: lane j of leaf r is
// first[r * step + j], for the active lanes.
template <class T, int Lanes, LaneFill Fill>
struct RunLaneLeaves {
    T const* first = nullptr;
    std::size_t step = 0;
    std::size_t active = 0;

    [[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> operator()(std::size_t leaf) const noexcept {
        return load_lanes_<T, Lanes, Fill>(first + leaf * step, active);
    }
};

// The leaves of a vector tree of a dot product: leaf i is the product
// left[i] * right[i], and vector i is the Lanes products from product
// i * Lanes, for the vector engine of foundation/core/Reduce.h.
template <class T, int Lanes>
struct ProductVectorLeaves {
    T const* left = nullptr;
    T const* right = nullptr;

    [[nodiscard]] CRUCIBLE_INLINE T operator()(std::size_t leaf) const noexcept { return left[leaf] * right[leaf]; }
    [[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> vector(std::size_t vector) const noexcept {
        std::size_t const offset = vector * static_cast<std::size_t>(Lanes);
        return simd::load<simd::vec<T, Lanes>>(BaseLayerRead{}, left + offset)
             * simd::load<simd::vec<T, Lanes>>(BaseLayerRead{}, right + offset);
    }
    [[nodiscard]] CRUCIBLE_INLINE ProductVectorLeaves after(std::size_t leaf) const noexcept {
        return ProductVectorLeaves{left + leaf, right + leaf};
    }
};

// The tree of the count products of two consecutive runs, with vectors of
// Lanes lanes, for a count of at least one.
template <class T, int Lanes>
[[nodiscard]] CRUCIBLE_INLINE T product_run_by_tree_(T const* left, T const* right, std::size_t count) noexcept {
    return tree_vector_run_<T, Lanes>(ProductVectorLeaves<T, Lanes>{left, right}, count);
}

// The row path of one row of outputs by Order: each vector of Lanes outputs
// from out, and the prefix of the outputs that remain.  make_leaves gives the
// leaves of the vector at an output position for a fill and a count of
// active lanes.
template <class Order, class T, int Lanes, class MakeLeaves>
void write_rows_of_lanes_(T* out, std::size_t outputs, std::size_t leaves, MakeLeaves const& make_leaves) noexcept {
    using Vector = simd::vec<T, Lanes>;
    constexpr auto lanes = static_cast<std::size_t>(Lanes);
    std::size_t position = 0;
    for (; position + lanes <= outputs; position += lanes) {
        Vector const sums =
            Order::template combine<Vector>(make_leaves.template operator()<LaneFill::Full>(position, lanes), leaves);
        simd::store(BaseLayerRead{}, simd::canonicalize_nans(sums), out + position);
    }
    if (position < outputs) {
        std::size_t const active = outputs - position;
        Vector const sums = Order::template combine<Vector>(
            make_leaves.template operator()<LaneFill::Prefix>(position, active), leaves);
        simd::store_prefix(BaseLayerRead{}, simd::canonicalize_nans(sums), out + position, active);
    }
}

// The matrix product by Order on the plain views, with Lanes lanes (the
// paths).  Only the tree has the dot path.  One column of fused chains takes
// the scalar path, because a vector would hold one output and idle lanes.
template <class Order, class T, int Lanes>
[[nodiscard]] Result<Unit, ProductError> multiply_in_order_(StridedView<T, 2> const& out,
                                                            StridedView<T const, 2> const& left,
                                                            StridedView<T const, 2> const& right) noexcept {
    constexpr bool is_tree = std::is_same_v<Order, TreeOrder>;
    auto const& out_lanes = strided_lanes_of_(out);
    auto const& left_lanes = strided_lanes_of_(left);
    auto const& right_lanes = strided_lanes_of_(right);
    std::size_t const rows = out_lanes.sizes[0];
    std::size_t const columns = out_lanes.sizes[1];
    std::size_t const depth = left_lanes.sizes[1];
    if (left_lanes.sizes[0] != rows || right_lanes.sizes[0] != depth || right_lanes.sizes[1] != columns) {
        return err(ProductError::ShapeMismatch);
    }
    if (rows == 0 || columns == 0) return Unit{};
    if (depth != 0 && (::foundation::core::shares_bytes(out, left) || ::foundation::core::shares_bytes(out, right))) {
        return err(ProductError::OutputOverlapsInput);
    }
    T* const target = strided_first_of_(out);
    std::size_t const out_row = out_lanes.strides[0];
    std::size_t const out_column = out_lanes.strides[1];
    if (depth == 0) {
        for (std::size_t row = 0; row < rows; ++row) {
            for (std::size_t column = 0; column < columns; ++column) {
                target[row * out_row + column * out_column] = T{};
            }
        }
        return Unit{};
    }
    T const* const left_first = strided_first_of_(left);
    T const* const right_first = strided_first_of_(right);
    std::size_t const left_row = left_lanes.strides[0];
    std::size_t const left_step = left_lanes.strides[1];
    std::size_t const right_step = right_lanes.strides[0];
    std::size_t const right_column = right_lanes.strides[1];
    bool const has_row_strides = right_column == 1 && out_column == 1;
    bool const is_row = is_tree ? columns == 1 || has_row_strides : columns != 1 && has_row_strides;
    if constexpr (is_tree) {
        if (depth == 1 || (left_step == 1 && right_step == 1)) {
            for (std::size_t row = 0; row < rows; ++row) {
                for (std::size_t column = 0; column < columns; ++column) {
                    target[row * out_row + column * out_column] = fp::canonicalize_nan(product_run_by_tree_<T, Lanes>(
                        left_first + row * left_row, right_first + column * right_column, depth));
                }
            }
            return Unit{};
        }
    }
    if (is_row) {
        for (std::size_t row = 0; row < rows; ++row) {
            T const* const left_of_row = left_first + row * left_row;
            auto const make_leaves = [&]<LaneFill Fill>(std::size_t position, std::size_t active) noexcept {
                return ProductLaneLeaves<T, Lanes, Fill>{left_of_row, right_first + position, left_step, right_step,
                                                         active};
            };
            write_rows_of_lanes_<Order, T, Lanes>(target + row * out_row, columns, depth, make_leaves);
        }
        return Unit{};
    }
    for (std::size_t row = 0; row < rows; ++row) {
        for (std::size_t column = 0; column < columns; ++column) {
            ProductLeaves<T> const leaves{left_first + row * left_row, right_first + column * right_column, left_step,
                                          right_step};
            target[row * out_row + column * out_column] =
                fp::canonicalize_nan(Order::template combine<T>(leaves, depth));
        }
    }
    return Unit{};
}

// The sum of runs on the plain views, with Lanes lanes (the paths).
template <class T, int Lanes>
[[nodiscard]] Result<Unit, ProductError> sum_strided_runs_by_tree_(StridedView<T, 1> const& out,
                                                                   StridedView<T const, 2> const& runs) noexcept {
    auto const& out_lanes = strided_lanes_of_(out);
    auto const& run_lanes = strided_lanes_of_(runs);
    std::size_t const outputs = out_lanes.sizes[0];
    std::size_t const count = run_lanes.sizes[0];
    if (run_lanes.sizes[1] != outputs) return err(ProductError::ShapeMismatch);
    if (outputs == 0) return Unit{};
    if (count != 0 && ::foundation::core::shares_bytes(out, runs)) return err(ProductError::OutputOverlapsInput);
    T* const target = strided_first_of_(out);
    std::size_t const out_step = out_lanes.strides[0];
    if (count == 0) {
        for (std::size_t output = 0; output < outputs; ++output) {
            target[output * out_step] = T{};
        }
        return Unit{};
    }
    T const* const first = strided_first_of_(runs);
    std::size_t const run_step = run_lanes.strides[0];
    std::size_t const element_step = run_lanes.strides[1];
    if (count == 1 || run_step == 1) {
        for (std::size_t output = 0; output < outputs; ++output) {
            target[output * out_step] =
                fp::canonicalize_nan(sum_run_by_tree_<T, Lanes>(first + output * element_step, count));
        }
        return Unit{};
    }
    if (outputs == 1 || (element_step == 1 && out_step == 1)) {
        auto const make_leaves = [&]<LaneFill Fill>(std::size_t position, std::size_t active) noexcept {
            return RunLaneLeaves<T, Lanes, Fill>{first + position, run_step, active};
        };
        write_rows_of_lanes_<TreeOrder, T, Lanes>(target, outputs, count, make_leaves);
        return Unit{};
    }
    for (std::size_t output = 0; output < outputs; ++output) {
        target[output * out_step] = fp::canonicalize_nan(
            sum_leaves_by_tree_<T>(StepLeaves<T>{first + output * element_step, run_step}, 0, count));
    }
    return Unit{};
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of the products left[i] * right[i] with Lanes lanes in each
// vector, by the order.  The two arguments can swap with no change of a bit.
// Two Views of different counts give LengthMismatch, and an empty View gives
// +0.  Complexity: O(n).
template <int Lanes, class T>
    requires TreeSumElement<T> && detail::TreeLanes<Lanes>
[[nodiscard]] Result<T, LengthMismatch> sum_products_by_tree_in_lanes(View<T const> left,
                                                                      View<T const> right) noexcept {
    if (left.size() != right.size()) return err(LengthMismatch{});
    if (left.size() == 0) return T{};
    return fp::canonicalize_nan(detail::product_run_by_tree_<T, Lanes>(
        first_of_(detail::BaseLayerRead{}, left), first_of_(detail::BaseLayerRead{}, right), left.size()));
}

// The tree sum of the products with the lanes of one register of the target.
[[nodiscard]] inline Result<float, LengthMismatch> sum_products_by_tree(View<float const> left,
                                                                        View<float const> right) noexcept {
    return sum_products_by_tree_in_lanes<simd::native_lanes<float>>(left, right);
}

[[nodiscard]] inline Result<double, LengthMismatch> sum_products_by_tree(View<double const> left,
                                                                         View<double const> right) noexcept {
    return sum_products_by_tree_in_lanes<simd::native_lanes<double>>(left, right);
}

// The tree sum of the products of each grain of a product range: partial i
// is the tree sum of the products left[k] * right[k] of the grain first + i,
// with the lanes of one register of the target.  sum_by_tree of all the
// partials of the run then gives the bits of sum_products_by_tree of the
// run, because each grain is a node of its tree.  The range holds its two
// runs of one count and its grains, so the door checks nothing.  Complexity:
// O(Grain) for each partial.
template <std::size_t Grain, class T, class Out>
    requires TreeSumElement<T>
void sum_product_grains_by_tree(GrainRange<GrainInputs::RunPair, Grain, T, Out> range) noexcept {
    View<T const> const left = range.run();
    View<T const> const right = range.second();
    GrainId const first = range.first();
    Out partials = static_cast<GrainRange<GrainInputs::RunPair, Grain, T, Out>&&>(range).take_out();
    detail::sum_grains_by_tree_<Grain, T>(
        detail::ProductVectorLeaves<T, simd::native_lanes<T>>{first_of_(detail::BaseLayerRead{}, left),
                                                              first_of_(detail::BaseLayerRead{}, right)},
        left.size(), first.raw(), first_of_(detail::BaseLayerRead{}, partials), partials.size());
}

// The matrix product out = left * right by the tree with Lanes lanes in each
// vector (the order of the tree and the paths).  The sizes give ShapeMismatch
// when they do not agree, and an output that shares an element with a factor
// gives OutputOverlapsInput.  Each error comes before the first write.  The
// factors come by reference, so a call with the roles compiles to the
// instructions of a call with the plain views.  Complexity: O(M * N * K).
template <int Lanes, class T, std::size_t Rank, class Brand>
    requires TreeSumElement<T> && detail::TreeLanes<Lanes> && (Rank == 2)
[[nodiscard]] Result<Unit, ProductError>
multiply_by_tree_in_lanes(StridedViewMut<T, Rank, Brand>& out, std::type_identity_t<LeftFactorOf<T>> const& left,
                          std::type_identity_t<RightFactorOf<T>> const& right) noexcept {
    return detail::multiply_in_order_<detail::TreeOrder, T, Lanes>(detail::writable_view_of_(out), left.value(),
                                                                   right.value());
}

// The matrix product with the lanes of one register of the target.
template <class T, std::size_t Rank, class Brand>
    requires TreeSumElement<T> && (Rank == 2)
[[nodiscard]] Result<Unit, ProductError>
multiply_by_tree(StridedViewMut<T, Rank, Brand>& out, std::type_identity_t<LeftFactorOf<T>> const& left,
                 std::type_identity_t<RightFactorOf<T>> const& right) noexcept {
    return detail::multiply_in_order_<detail::TreeOrder, T, simd::native_lanes<T>>(detail::writable_view_of_(out),
                                                                                   left.value(), right.value());
}

// The matrix product out = left * right by the fused chains with Lanes lanes in
// each vector (the order of the fused chains and the paths).  The errors are
// those of multiply_by_tree, and each one comes before the first write.
// Complexity: O(M * N * K).
template <int Lanes, class T, std::size_t Rank, class Brand>
    requires TreeSumElement<T> && detail::TreeLanes<Lanes> && (Rank == 2)
[[nodiscard]] Result<Unit, ProductError>
multiply_by_fused_chains_in_lanes(StridedViewMut<T, Rank, Brand>& out,
                                  std::type_identity_t<LeftFactorOf<T>> const& left,
                                  std::type_identity_t<RightFactorOf<T>> const& right) noexcept {
    return detail::multiply_in_order_<detail::FusedChainOrder, T, Lanes>(detail::writable_view_of_(out), left.value(),
                                                                         right.value());
}

// The matrix product by the fused chains with the lanes of one register of the
// target.
template <class T, std::size_t Rank, class Brand>
    requires TreeSumElement<T> && (Rank == 2)
[[nodiscard]] Result<Unit, ProductError>
multiply_by_fused_chains(StridedViewMut<T, Rank, Brand>& out, std::type_identity_t<LeftFactorOf<T>> const& left,
                         std::type_identity_t<RightFactorOf<T>> const& right) noexcept {
    return detail::multiply_in_order_<detail::FusedChainOrder, T, simd::native_lanes<T>>(detail::writable_view_of_(out),
                                                                                         left.value(), right.value());
}

// The tree sum of the runs of runs, element by element, with Lanes lanes in
// each vector, by the order and the paths.  The count of the outputs must be
// the size of a run, else the call gives ShapeMismatch.  An output that shares
// an element with the runs gives OutputOverlapsInput.  No run gives +0 at each
// output.  Complexity: O(R * N).
template <int Lanes, class T, std::size_t Rank, class Brand>
    requires TreeSumElement<T> && detail::TreeLanes<Lanes> && (Rank == 1)
[[nodiscard]] Result<Unit, ProductError>
sum_strided_runs_by_tree_in_lanes(StridedViewMut<T, Rank, Brand>& out,
                                  std::type_identity_t<StridedView<T const, 2>> runs) noexcept {
    return detail::sum_strided_runs_by_tree_<T, Lanes>(detail::writable_view_of_(out), runs);
}

// The sum of runs with the lanes of one register of the target.
template <class T, std::size_t Rank, class Brand>
    requires TreeSumElement<T> && (Rank == 1)
[[nodiscard]] Result<Unit, ProductError>
sum_strided_runs_by_tree(StridedViewMut<T, Rank, Brand>& out,
                         std::type_identity_t<StridedView<T const, 2>> runs) noexcept {
    return sum_strided_runs_by_tree_in_lanes<simd::native_lanes<T>>(out, runs);
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace foundation::core
