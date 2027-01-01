#pragma once

// The tree reduce of the Region family: a reduce of a View in one stated
// order.  The result has the same bits for each thread count, each schedule,
// each count of SIMD lanes and each host, in the mode of the base
// (foundation/core/FpMode.h).
//
//   reduce_by_tree(view, combine)
//                                the tree of the elements with a combine of
//                                the caller, or no value for an empty View
//   sum_by_tree(view)            the tree sum of a View of float or double,
//                                with SIMD lanes.  An empty View gives +0
//   sum_by_tree_in_lanes<L>(view)
//                                the same sum with L lanes, for a test of the
//                                rule that the lanes change no bit
//   sum_runs_by_tree(runs, sums) the tree sum of K runs of one count, element
//                                by element: sums[i] is the tree of run 0 at
//                                i, run 1 at i, and so on, in run order.  The
//                                sums can be the View of a run, and no other
//                                overlap of a run and the sums is permitted
//   sum_segments_by_tree(view, offsets, sums)
//   reduce_segments_by_tree(view, offsets, results, empty, combine)
//                                the tree of each segment [offsets[s],
//                                offsets[s + 1]) of the elements
//   check_segment_offsets(n, offsets, S)
//                                the check of the offsets of S segments
//   mint_checked_segments(view, offsets, outputs)
//                                the CheckedSegments of the elements with
//                                their outputs, checked one time.  The doors
//                                sum_segments_by_tree(segments) and
//                                reduce_segments_by_tree(segments, empty,
//                                combine) check nothing, and split_by cuts the
//                                segments into parts with no check
//   count_tree_grains<G>(n), mint_grain_range<G>(run, first, partials),
//   sum_grains_by_tree(range), reduce_grains_by_tree(range, combine)
//                                the split of a run into grains of G
//                                elements, for a parallel reduce: the tree of
//                                the grain results is the tree of the run.  A
//                                GrainRange holds its run, its grains and its
//                                output, and a mint checks it one time
//   GrainPlan<G>{units}          the plan of a loop over the grains of G
//                                units of a run, which for_each_grain_range
//                                of fixy/concurrent/Spawn.h cuts into ranges
//   count_tree_depth(n)          the depth of the tree of n elements, which
//                                gives the error bound
//   write_tree_plan(steps), plan_tree<N>(), evaluate_tree_plan(...)
//                                the tree as a list of combine steps, and an
//                                evaluation of such a list
//
// Each output is a ViewMut of a frame door (foundation/core/Region.h), which
// the call takes by value, so the output has one writer by its type.  The
// inputs are Views.
//
// Order
//   The tree of a run of n elements splits the run at p, the largest power of
//   two below n.  The left part holds the elements [0, p), and the right part
//   holds the elements [p, n).  Each part splits by the same rule, down to one
//   element.  Each node combines the result of its left part, as the left
//   operand, with the result of its right part.  The tree of 3 elements is
//   (x0 + x1) + x2, and the tree of 6 elements is
//   ((x0 + x1) + (x2 + x3)) + (x4 + x5).
//
//   The same tree in a second form: write n as a sum of different powers of
//   two, from the largest.  The run divides into blocks of these sizes, in
//   that order.  Each block is a full balanced tree, and the results of the
//   blocks combine from the right: B1 + (B2 + (... + Br)).
//
//   Each aligned block [k * 2^j, (k + 1) * 2^j) inside the run is a node of
//   the tree, and so is the last part [k * 2^j, n) of the run.  So a split of
//   the run into grains of a power of two splits the tree at its nodes, and
//   the tree of the results of the grains is the tree of the same rule over
//   the grains.  A thread count, a schedule and a grain change no operand of
//   any combine.
//
// Lanes
//   sum_by_tree loads L consecutive elements into one vector, with L the count
//   of lanes of one register of the target (foundation/Simd.h).  A merge of
//   two vectors adds the even lanes and the odd lanes of the two
//   (simd::pick_even_lanes, simd::pick_odd_lanes): it forms the sums of the adjacent
//   pairs of 2L consecutive subtrees, and each such sum is a node of the tree
//   above.  The lower subtree is the left operand of each lane.  The last
//   vector of a block reduces its lanes with the same pairs.  So the lanes
//   compute nodes of the tree and no other sum, and 4, 8 or 16 lanes give the
//   same bits.  A test compares each count of lanes with the scalar tree.
//
// Error bound
//   The tree has the depth d = count_tree_depth(n) = ceil(log2 n).  With the round
//   to nearest of IEEE 754, the computed sum s' of the elements x_i holds
//   |s' - s| <= gamma(d) * sum |x_i|, with gamma(d) = d * u / (1 - d * u), and
//   the unit roundoff u = 2^-24 for float and 2^-53 for double (Higham,
//   Accuracy and Stability of Numerical Algorithms, second edition, section
//   4.2).  The bound needs d * u < 1, which each count of a View gives, and no
//   partial sum that overflows.  An add with a subnormal result is exact, so
//   the bound needs no term for an underflow.  sum_runs_by_tree has the depth
//   count_tree_depth(K) at each element, and a segment has the depth of its count.
//
// Values outside the bound
//   A NaN element or an overflow gives a NaN or an infinity.  An infinity has
//   the same bits on each host, but a NaN does not.  x86 keeps the payload of
//   one operand and gives 0xFFC00000 for inf + -inf, aarch64 gives its default
//   NaN 0x7FC00000, and GCC can swap the operands of an add.  So each output
//   of a sum form that is a NaN is the canonical NaN quiet_nan_of<T> of
//   foundation/core/Number.h: 0x7FC00000 for a float, 0x7FF8000000000000 for
//   a double.  The rule costs one compare and one select at each output, also
//   at an output of one element.  Each other output keeps the bits of its
//   adds.  The forms with the combine of a caller give the bits of the
//   combine, so the caller states the rule of its combine.  A select or a
//   copy of the base keeps the bits of its value.
//
// Costs
//   reduce_by_tree makes one combine for each element after the first, with a
//   recursion of depth ceil(log2 n) + popcount(n).  For a value that copies as
//   bytes and has a default value (TreeLeafValue), each aligned block of a
//   power of two of at most 256 elements is a leaf: a pass over a scratch
//   array, level by level, with no call.  A long run then makes about one
//   call for each 128 elements, and the loops of a plain combine are vector
//   loops.  Each other value takes the recursion, with about one call for
//   each two elements.  sum_by_tree makes one load and about two shuffles and
//   one add for each vector.  No operation allocates, and each split form
//   takes its partials from the caller.
//
// Calls of a combine
//   The tree states the two operands of each combine, and not the sequence of
//   the calls: a leaf makes the combines of one level before the next level.
//   So a combine gives a value that depends only on its two operands.  Each
//   door calls the combine as const and refuses one that has only a call that
//   is not const, so no call changes a plain member or a value capture of the
//   combine (WritingTreeCombine).  Three states stay open, because the type of
//   the combine does not show them: a mutable member, an object behind a
//   reference or a pointer of the combine, and an object of static or thread
//   storage that the call names.  A result must not depend on them.
//
// Target
//   sum_by_tree, sum_by_tree_in_lanes, sum_runs_by_tree, sum_segments_by_tree and
//   sum_grains_by_tree read the vector width of the target.  So they and their
//   SIMD helpers are in the inline namespace CRUCIBLE_SIMD_TARGET (the target
//   namespace of foundation/Platform.h).  The forms with the combine of a
//   caller, the types and the plans read no target, and they stay outside it.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Simd.h>
#include <foundation/core/Array.h>
#include <foundation/core/Bits.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Float.h>
#include <foundation/core/Id.h>
#include <foundation/core/Number.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Side.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

// A value of a tree: an object that a combine copies, with no throw.
template <class T>
concept TreeValue = std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>
                 && std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_move_constructible_v<T>
                 && std::is_nothrow_destructible_v<T>;

// A combine of a tree: it takes the left operand and the right operand in a
// call as const, gives a value of the same type, does not throw, and passes the
// gates of a body that a door calls many times as const (RepeatGates of
// foundation/core/DoorGates.h).  It holds no linear value by value: a door calls the
// combine many times and ends it, and a call is no consume.  It stores no borrow outside
// the door, and it keeps none for its next call: an operand can be a partial value of the
// tree, which ends in the door.  So the value that it gives borrows no part of an operand
// either.  That test is by type (BorrowsNoPart of foundation/core/Choice.h): it refuses a
// value with a View of floats beside a float of its own, and it lets a value hold a Ref of a
// type that the value has no part of.  A value of the first kind holds the index of its run.
template <class Combine, class T>
concept TreeCombine = ::foundation::linear::LentNothrowCall<Combine const&, T const&, T const&>
                   && std::same_as<::foundation::linear::lent_result_t<Combine const&, T const&, T const&>, T>
                   && RepeatGates<Combine const> && BorrowsNoPart<T, T>;

// A combine that holds a linear value by value: the deleted twin of each
// door of a tree and of a scan binds to it.  The test reads no call, as the
// twin of call_lent does, so it holds for each element type T.
template <class Combine, class T>
concept LinearTreeCombine = LinearBody<Combine>;

// A combine that holds no linear value by value and stores a borrow outside
// the door or for its next call: the store twin of each door of a tree and of a
// scan binds to it.
template <class Combine, class T>
concept StoringTreeCombine =
    StoringRepeatBody<Combine const> && ::foundation::linear::LentCall<Combine&, T const&, T const&>;

// A combine that passes the gates of a body, and whose call that is not const
// does what no const call of it does: it takes the operands, or it does so with no
// throw.  The write twin of each door of a tree and of a scan binds to it.
template <class Combine, class T>
concept WritingTreeCombine = RepeatGates<Combine const>
                          && ((::foundation::linear::LentCall<Combine&, T const&, T const&>
                               && !::foundation::linear::LentCall<Combine const&, T const&, T const&>)
                              || (::foundation::linear::LentNothrowCall<Combine&, T const&, T const&>
                                  && !::foundation::linear::LentNothrowCall<Combine const&, T const&, T const&>));

// The reason of each write twin.
#define CRUCIBLE_WRITING_COMBINE_REFUSAL                                                                               \
    "the call of the combine is not const, so a call can change the next one, and the tree states no sequence of its " \
    "calls: make the noexcept call operator const, and drop the mutable of a lambda.  A state that each element adds " \
    "to is a part of the value of the tree"

// An element of sum_by_tree: a float or a double.
template <class T>
concept TreeSumElement = std::same_as<T, float> || std::same_as<T, double>;

// A grain of a split: a power of two of elements.
template <std::size_t Grain>
concept TreeGrain = has_single_bit(Grain);

// The depth of the tree of count elements: ceil(log2 count), and 0 for 0 or
// 1 element.  The error bound of a sum reads it.
[[nodiscard]] constexpr int count_tree_depth(std::size_t count) noexcept {
    return count <= 1 ? 0 : bit_width(count - 1);
}

namespace detail {

// The add of a tree sum.  The left operand is the result of the lower
// elements.
struct TreeAdd {
    template <class T>
    [[nodiscard]] constexpr T operator()(T const& left, T const& right) const noexcept {
        return left + right;
    }
};

// The largest leaf of the tree of a combine: a power of two of elements.
inline constexpr std::size_t tree_leaf_count = 256;

// The largest value, in bytes, that the leaves of a combine keep in a scratch
// array: the scratch of the largest leaf then holds at most 12 KB.
inline constexpr std::size_t tree_leaf_value_bytes = 64;

// A value that the leaves of a combine keep in a scratch array: a default
// value, a copy and an assignment of the bytes with no other effect, and at
// most tree_leaf_value_bytes bytes.
template <class T>
concept TreeLeafValue = std::is_trivially_copyable_v<T> && std::is_nothrow_default_constructible_v<T>
                     && std::is_nothrow_copy_assignable_v<T> && sizeof(T) <= tree_leaf_value_bytes;

// One level of a leaf: the Width values of target from the 2 * Width values
// of source, each the combine of an adjacent pair, the lower value as the left
// operand.  The count is a constant, so the loop of a plain combine is a
// vector loop with no tail.
template <std::size_t Width, class T, class Combine>
CRUCIBLE_INLINE constexpr void combine_level_(T const* source, T* target, Combine const& combine) noexcept {
    for (std::size_t position = 0; position < Width; ++position) {
        target[position] = ::foundation::linear::call_lent(combine, source[2 * position], source[2 * position + 1]);
    }
}

// The levels of a leaf from Width values in source, with target for the next
// level: the two scratch arrays take turns, so no level writes a value that it
// reads.
template <std::size_t Width, class T, class Combine>
[[nodiscard]] CRUCIBLE_INLINE constexpr T tree_of_levels_(T* source, T* target, Combine const& combine) noexcept {
    if constexpr (Width == 1) {
        return source[0];
    } else {
        combine_level_<Width / 2>(source, target, combine);
        return tree_of_levels_<Width / 2>(target, source, combine);
    }
}

// The balanced tree of the Count elements from first, a power of two from 8
// to tree_leaf_count, level by level.  The first level combines each adjacent
// pair of elements, and each later level combines each adjacent pair of the
// level below it, with the lower value as the left operand.  Each value of a
// level is the node of the order over its aligned block, so the last value is
// the tree of the run.  Count - 1 combines.
template <std::size_t Count, class T, class Combine>
[[nodiscard]] constexpr T tree_of_leaf_(T const* first, Combine const& combine) noexcept {
    T low[Count / 2]{};
    T high[Count / 4]{};
    combine_level_<Count / 2>(first, low, combine);
    return tree_of_levels_<Count / 2>(low, high, combine);
}

// The leaves of the tree of a combine.
enum class TreeLeaves : std::uint8_t {
    // Each part of up to four elements has its tree inline: the form for the
    // short runs of the sum forms, which take no leaf.
    Inline,
    // A part of a TreeLeafValue of a power of two from 8 to tree_leaf_count
    // takes the leaf of its count.
    Blocked,
};

// The leaves of a tree over a run: leaf i is the element i of the run, and
// after(k) gives the leaves of the run from its element k.  A cursor of one
// address passes in one register, as the address alone does.  A leaf is a
// reference to its element, so a combine reads a large value in place, and
// the Blocked trees read the run as an array from the address of leaf 0.
template <class T>
class RunLeaves {
    T const* first_ = nullptr;

public:
    CRUCIBLE_INLINE constexpr explicit RunLeaves(T const* first) noexcept : first_{first} {}

    [[nodiscard]] CRUCIBLE_INLINE constexpr T const& operator()(std::size_t leaf) const noexcept {
        return first_[leaf];
    }
    [[nodiscard]] CRUCIBLE_INLINE constexpr RunLeaves after(std::size_t leaf) const noexcept {
        return RunLeaves{first_ + leaf};
    }
};

// True for the leaves of a run, which the Blocked trees read as an array.
template <class Leaves>
inline constexpr bool is_run_leaves_ = false;
template <class T>
inline constexpr bool is_run_leaves_<RunLeaves<T>> = true;

// The leaves of a tree from the leaf first of a leaf class that gives leaf i
// as leaves(i), such as a class with a stride.  The cursor holds the address
// of the class and the first leaf, two registers, as a reference and an index
// do.  The class outlives each cursor, because the tree ends in the call.
template <class Leaves>
struct LeavesFrom {
    Leaves const* leaves = nullptr;
    std::size_t first = 0;

    [[nodiscard]] CRUCIBLE_INLINE constexpr auto operator()(std::size_t leaf) const noexcept {
        return (*leaves)(first + leaf);
    }
    [[nodiscard]] CRUCIBLE_INLINE constexpr LeavesFrom after(std::size_t leaf) const noexcept {
        return LeavesFrom{leaves, first + leaf};
    }
};

// The combine of a caller, which the tree takes by its address: one register,
// as a reference does.  The add of a tree sum is an empty TreeAdd, which takes
// no register.
template <class Combine>
struct CombineAt {
    Combine const* combine = nullptr;

    template <class T>
    [[nodiscard]] CRUCIBLE_INLINE constexpr T operator()(T const& left, T const& right) const noexcept {
        return ::foundation::linear::call_lent(*combine, left, right);
    }
};

// The tree of the count leaves of leaves, by the rule of the order, for a
// count of at least 1: the one scalar engine of the trees of the base.  Value
// is a scalar, or a vector whose lanes are independent trees.  leaves(i) gives
// leaf i, and leaves.after(k) gives the leaves from leaf k.  A part of up to
// four leaves has its tree inline.  With the Blocked leaves, a run of a
// TreeLeafValue of a power of two from 8 to tree_leaf_count takes the leaf of
// its count, so a long run makes about one call for each 128 elements.  Each
// other part makes about one call for each two leaves.  The check file of
// foundation/core/Product.h compares the tree with the tree of reduce_by_tree
// for each count to 64.
template <TreeLeaves Kind, class Value, class Leaves, class Combine>
[[nodiscard]] constexpr Value tree_of_leaves_(Leaves leaves, std::size_t count, Combine combine) noexcept {
    if constexpr (Kind == TreeLeaves::Blocked && TreeLeafValue<Value> && is_run_leaves_<Leaves>) {
        // The count is at least 1, so the run has a leaf 0.
        Value const* const first = __builtin_addressof(::foundation::linear::call_lent(leaves, std::size_t{0}));
        switch (count) {
            case 8:
                return tree_of_leaf_<8>(first, combine);
            case 16:
                return tree_of_leaf_<16>(first, combine);
            case 32:
                return tree_of_leaf_<32>(first, combine);
            case 64:
                return tree_of_leaf_<64>(first, combine);
            case 128:
                return tree_of_leaf_<128>(first, combine);
            case tree_leaf_count:
                return tree_of_leaf_<tree_leaf_count>(first, combine);
            default:
                break;
        }
    }
    using ::foundation::linear::call_lent;
    switch (count) {
        case 1:
            return call_lent(leaves, std::size_t{0});
        case 2:
            return call_lent(combine, call_lent(leaves, std::size_t{0}), call_lent(leaves, std::size_t{1}));
        case 3: {
            Value const pair = call_lent(combine, call_lent(leaves, std::size_t{0}), call_lent(leaves, std::size_t{1}));
            return call_lent(combine, pair, call_lent(leaves, std::size_t{2}));
        }
        case 4: {
            Value const low = call_lent(combine, call_lent(leaves, std::size_t{0}), call_lent(leaves, std::size_t{1}));
            Value const high = call_lent(combine, call_lent(leaves, std::size_t{2}), call_lent(leaves, std::size_t{3}));
            return call_lent(combine, low, high);
        }
        default:
            break;
    }
    std::size_t const split = bit_floor(count - 1);
    Value const left = tree_of_leaves_<Kind, Value>(leaves, split, combine);
    Value const right = tree_of_leaves_<Kind, Value>(leaves.after(split), count - split, combine);
    return call_lent(combine, left, right);
}

inline namespace CRUCIBLE_SIMD_TARGET {

// The merge of two vectors of Lanes consecutive subtrees each: the sums of
// the adjacent pairs of the 2 * Lanes subtrees, in order.
template <class T, int Lanes>
[[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> merge_tree_vectors_(simd::vec<T, Lanes> low,
                                                                      simd::vec<T, Lanes> high) noexcept {
    return simd::pick_even_lanes(low, high) + simd::pick_odd_lanes(low, high);
}

// The tree of the lanes of one vector: the adjacent pairs, then the pairs of
// the pairs, down to one value.  Each step keeps its pairs in a named vector.
// On aarch64 a vec of more than 16 bytes returns in memory.  If the add builds
// its result in the argument slot of the next step, GCC 16 with UBSan at -O1
// warns that the slot can be uninitialized, which is false.  The named vector
// prevents that warning, and the code at -O3 is the same.
template <class T, int Lanes>
[[nodiscard]] CRUCIBLE_INLINE T reduce_tree_lanes_(simd::vec<T, Lanes> lanes) noexcept {
    if constexpr (Lanes == 2) {
        return lanes[index<0>()] + lanes[index<1>()];
    } else {
        simd::vec<T, Lanes / 2> const pairs = simd::pick_even_lanes(lanes) + simd::pick_odd_lanes(lanes);
        return reduce_tree_lanes_<T, Lanes / 2>(pairs);
    }
}

// The leaves of a vector tree of a sum: vector i is the Lanes elements from
// element i * Lanes, and leaf i is element i, for the scalar tree of a part
// of fewer than Lanes elements.  Each vector is a full vector, so no load
// is wider than the stores before it to the same bytes (the store
// forwarding note of foundation/core/Scan.h).
template <class T, int Lanes>
class RunVectorLeaves {
    T const* first_ = nullptr;

public:
    CRUCIBLE_INLINE constexpr explicit RunVectorLeaves(T const* first) noexcept : first_{first} {}

    [[nodiscard]] CRUCIBLE_INLINE T const& operator()(std::size_t leaf) const noexcept { return first_[leaf]; }
    [[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> vector(std::size_t vector) const noexcept {
        return simd::load<simd::vec<T, Lanes>>(BaseLayerRead{}, first_ + vector * static_cast<std::size_t>(Lanes));
    }
    [[nodiscard]] CRUCIBLE_INLINE RunVectorLeaves after(std::size_t leaf) const noexcept {
        return RunVectorLeaves{first_ + leaf};
    }
};

// The vector of a block of Vectors vectors of leaves, a power of two of at
// most 16.  Lane i holds the tree of the Vectors leaves of the block that
// start at leaf i * Vectors.  The recursion is a template, so the block is
// one straight run of loads, shuffles and adds.
template <class T, int Lanes, std::size_t Vectors, class Leaves>
[[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> tree_block_fixed_(Leaves leaves) noexcept {
    if constexpr (Vectors == 1) {
        return leaves.vector(0);
    } else {
        constexpr std::size_t half = Vectors / 2;
        simd::vec<T, Lanes> const low = tree_block_fixed_<T, Lanes, half>(leaves);
        simd::vec<T, Lanes> const high =
            tree_block_fixed_<T, Lanes, half>(leaves.after(half * static_cast<std::size_t>(Lanes)));
        return merge_tree_vectors_<T, Lanes>(low, high);
    }
}

// The vector of a block of vectors vectors of leaves, a power of two.  Lane
// i holds the tree of the vectors leaves that start at leaf i * vectors.  A
// block of more than 16 vectors is the merge of its two halves.
template <class T, int Lanes, class Leaves>
[[nodiscard]] simd::vec<T, Lanes> tree_block_(Leaves leaves, std::size_t vectors) noexcept {
    switch (vectors) {
        case 1:
            return tree_block_fixed_<T, Lanes, 1>(leaves);
        case 2:
            return tree_block_fixed_<T, Lanes, 2>(leaves);
        case 4:
            return tree_block_fixed_<T, Lanes, 4>(leaves);
        case 8:
            return tree_block_fixed_<T, Lanes, 8>(leaves);
        case 16:
            return tree_block_fixed_<T, Lanes, 16>(leaves);
        default:
            break;
    }
    std::size_t const half = vectors / 2;
    simd::vec<T, Lanes> const low = tree_block_<T, Lanes>(leaves, half);
    simd::vec<T, Lanes> const high = tree_block_<T, Lanes>(leaves.after(half * static_cast<std::size_t>(Lanes)), half);
    return merge_tree_vectors_<T, Lanes>(low, high);
}

// The tree sum of the count leaves of leaves, with vectors of Lanes lanes:
// the one vector engine of the sums of the base.  leaves(i) gives leaf i,
// leaves.vector(v) gives the Lanes leaves from leaf v * Lanes, and
// leaves.after(k) gives the leaves from leaf k.  The count is at least 1.  A
// part of fewer than Lanes leaves takes the scalar tree.  A part of a power of
// two takes a block of vectors.  Each other part splits by the rule of the
// order, so the recursion follows the right edge of the tree, with a depth of
// at most popcount(count).
template <class T, int Lanes, class Leaves>
[[nodiscard]] T tree_vector_run_(Leaves leaves, std::size_t count) noexcept {
    constexpr auto lanes = static_cast<std::size_t>(Lanes);
    if (count < lanes) return tree_of_leaves_<TreeLeaves::Inline, T>(leaves, count, TreeAdd{});
    if (has_single_bit(count)) return reduce_tree_lanes_<T, Lanes>(tree_block_<T, Lanes>(leaves, count / lanes));
    std::size_t const split = bit_floor(count - 1);
    T const left = tree_vector_run_<T, Lanes>(leaves, split);
    T const right = tree_vector_run_<T, Lanes>(leaves.after(split), count - split);
    return left + right;
}

// The tree sum of the count elements from first, with vectors of Lanes lanes.
// The count is at least 1.
template <class T, int Lanes>
[[nodiscard]] CRUCIBLE_INLINE T sum_run_by_tree_(T const* first, std::size_t count) noexcept {
    return tree_vector_run_<T, Lanes>(RunVectorLeaves<T, Lanes>{first}, count);
}

}  // namespace CRUCIBLE_SIMD_TARGET

// The count of the lanes of a test of sum_by_tree_in_lanes: a power of two from 2
// to 64.
template <int Lanes>
concept TreeLanes = Lanes >= 2 && Lanes <= 64 && has_single_bit(static_cast<unsigned>(Lanes));

}  // namespace detail

// The tree of the elements, by the rule of the order, with the combine of
// the caller, or no value for an empty View.  The combine runs one time for
// each element after the first.  Complexity: O(n) combines.
template <class T, std::size_t Extent, class Combine>
    requires TreeValue<std::remove_const_t<T>> && TreeCombine<Combine, std::remove_const_t<T>>
[[nodiscard]] constexpr Option<std::remove_const_t<T>> reduce_by_tree(View<T, Extent> elements,
                                                                      Combine combine) noexcept {
    ::foundation::linear::lend_kept(combine);
    using Value = std::remove_const_t<T>;
    if (elements.size() == 0) return none;
    Value const* const first = first_of_(detail::BaseLayerRead{}, elements);
    return Option<Value>::some(detail::tree_of_leaves_<detail::TreeLeaves::Blocked, Value>(
        detail::RunLeaves<Value>{first}, elements.size(), detail::CombineAt<Combine>{&combine}));
}

// A combine that holds a linear value by value binds to the first overload,
// a combine that stores a borrow outside the door to the second, and a combine
// with only a call that is not const to the third.  Each other door of a tree
// and of a scan has the same twins, so each refusal gives its reason
// (LinearTreeCombine, StoringTreeCombine and WritingTreeCombine).
template <class T, std::size_t Extent, class Combine>
    requires LinearTreeCombine<Combine, std::remove_const_t<T>>
void reduce_by_tree(View<T, Extent> elements, Combine combine) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, std::size_t Extent, class Combine>
    requires StoringTreeCombine<Combine, std::remove_const_t<T>>
void reduce_by_tree(View<T, Extent> elements, Combine combine) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
template <class T, std::size_t Extent, class Combine>
    requires WritingTreeCombine<Combine, std::remove_const_t<T>>
void reduce_by_tree(View<T, Extent> elements, Combine combine) = delete(CRUCIBLE_WRITING_COMBINE_REFUSAL);

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of the elements with Lanes lanes in each vector.  The count
// of lanes changes no bit (the lanes), so a test compares each count.  An
// empty View gives +0.  Complexity: O(n).
template <int Lanes, class T>
    requires TreeSumElement<T> && detail::TreeLanes<Lanes>
[[nodiscard]] T sum_by_tree_in_lanes(View<T const> elements) noexcept {
    if (elements.size() == 0) return T{};
    return fp::canonicalize_nan(
        detail::sum_run_by_tree_<T, Lanes>(first_of_(detail::BaseLayerRead{}, elements), elements.size()));
}

// The tree sum of the elements, with the lanes of one register of the
// target.  An empty View gives +0.  Complexity: O(n).
[[nodiscard]] inline float sum_by_tree(View<float const> elements) noexcept {
    return sum_by_tree_in_lanes<simd::native_lanes<float>>(elements);
}

[[nodiscard]] inline double sum_by_tree(View<double const> elements) noexcept {
    return sum_by_tree_in_lanes<simd::native_lanes<double>>(elements);
}

}  // namespace CRUCIBLE_SIMD_TARGET

// ── The sum of runs, element by element ─────────────────────────────────

namespace detail {

inline namespace CRUCIBLE_SIMD_TARGET {

// The leaves of a tree over runs: leaf i is the vector of Lanes elements at
// offset of run i.
template <class T, int Lanes>
struct RunsVectorLeaves {
    View<T const> const* runs = nullptr;
    std::size_t offset = 0;

    [[nodiscard]] CRUCIBLE_INLINE simd::vec<T, Lanes> operator()(std::size_t leaf) const noexcept {
        return simd::load<simd::vec<T, Lanes>>(BaseLayerRead{}, first_of_(BaseLayerRead{}, runs[leaf]) + offset);
    }
    [[nodiscard]] CRUCIBLE_INLINE RunsVectorLeaves after(std::size_t leaf) const noexcept {
        return RunsVectorLeaves{runs + leaf, offset};
    }
};

}  // namespace CRUCIBLE_SIMD_TARGET

// The leaves of a tree over runs: leaf i is the element at offset of run i.
template <class T>
struct RunsElementLeaves {
    View<T const> const* runs = nullptr;
    std::size_t offset = 0;

    [[nodiscard]] CRUCIBLE_INLINE T operator()(std::size_t leaf) const noexcept {
        return first_of_(BaseLayerRead{}, runs[leaf])[offset];
    }
    [[nodiscard]] CRUCIBLE_INLINE RunsElementLeaves after(std::size_t leaf) const noexcept {
        return RunsElementLeaves{runs + leaf, offset};
    }
};

// True when a run and the sums of count elements each share an element and
// do not start at one address.  With b the bytes of count elements, the runs
// share a byte at a shift exactly when the difference d of their first
// addresses lies in [-(b - 1), b - 1] and is not zero.  The test adds b - 1 to
// d as an unsigned word, so the range is one compare, and the start is one
// more, in place of a compare of each end of each run.  The words are the
// addresses as integers, as
// ByteRange of Region.h reads them, so two runs of different objects make no
// undefined compare of pointers.  The door of a View bounds its bytes by
// __PTRDIFF_MAX__, so 2 * b does not wrap.  A constant evaluation reads no
// address as a word, so it compares the first address of each run with the
// address of each other element of the other run, as classify_overlap does.
// Complexity: O(1) at run time, and O(count) in a constant evaluation.
template <class T>
[[nodiscard]] constexpr bool is_partial_overlap_(T const* run, T const* sums, std::size_t count) noexcept {
    if consteval {
        // Each compared address is an element of its run, so no compare
        // meets the address one past the end of an object.
        for (std::size_t position = 1; position < count; ++position) {
            if (run + position == sums || sums + position == run) return true;
        }
        return false;
    } else {
        std::uintptr_t const bytes = count * sizeof(T);
        std::uintptr_t const reach =
            __builtin_bit_cast(std::uintptr_t, run) - __builtin_bit_cast(std::uintptr_t, sums) + (bytes - 1);
        return count != 0 && reach < 2 * bytes - 1 && reach != bytes - 1;
    }
}

}  // namespace detail

// The error of a sum of runs.
enum class RunsError : std::uint8_t {
    // A run does not hold the count of the sums.
    LengthMismatch = 0,
    // A run and the sums share some elements, and they do not start at one
    // element.
    PartialOverlap = 1,
};

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of the runs element by element: sums[i] is the tree of the
// elements at i of the runs, in run order, by the rule of the order.  So a
// sum of K producers into one result has a fixed topology, and the order in
// which the producers finish changes no bit.  No run gives +0 in each sum.
//
// Each run must hold the count of sums, else the call gives LengthMismatch.
// The sums can be the same View as one run or more: each vector of sums is
// written after the reads of each run at its positions.  A run that shares
// some elements with the sums, and does not start at the first element of the
// sums, gives PartialOverlap.  Each error comes before the first write.
// Complexity: O(K) checks, then O(K * n) loads and adds, with a recursion of
// depth ceil(log2 K) for each vector of sums.
template <class T, class Brand, std::size_t Extent>
    requires TreeSumElement<T>
[[nodiscard]] Result<Unit, RunsError> sum_runs_by_tree(View<View<T const> const> runs,
                                                       ViewMut<T, Brand, Extent> sums) noexcept {
    constexpr int lanes = simd::native_lanes<T>;
    std::size_t const count = sums.size();
    T* const out = first_of_(detail::BaseLayerRead{}, sums);
    for (View<T const> const run : runs) {
        if (run.size() != count) return err(RunsError::LengthMismatch);
        if (detail::is_partial_overlap_(first_of_(detail::BaseLayerRead{}, run), out, count)) {
            return err(RunsError::PartialOverlap);
        }
    }
    if (runs.size() == 0) {
        fill(std::move(sums), T{});
        return Unit{};
    }
    View<T const> const* const first_run = first_of_(detail::BaseLayerRead{}, runs);
    std::size_t const whole = count - count % static_cast<std::size_t>(lanes);
    for (std::size_t offset = 0; offset < whole; offset += static_cast<std::size_t>(lanes)) {
        simd::store(detail::BaseLayerRead{},
                    simd::canonicalize_nans(detail::tree_of_leaves_<detail::TreeLeaves::Inline, simd::vec<T, lanes>>(
                        detail::RunsVectorLeaves<T, lanes>{first_run, offset}, runs.size(), detail::TreeAdd{})),
                    out + offset);
    }
    for (std::size_t offset = whole; offset < count; ++offset) {
        out[offset] = fp::canonicalize_nan(detail::tree_of_leaves_<detail::TreeLeaves::Inline, T>(
            detail::RunsElementLeaves<T>{first_run, offset}, runs.size(), detail::TreeAdd{}));
    }
    return Unit{};
}

}  // namespace CRUCIBLE_SIMD_TARGET

// ── The segments ────────────────────────────────────────────────────────

// The error of a list of the offsets of segments.
enum class SegmentError : std::uint8_t {
    // The offsets do not hold one more element than the results.
    CountMismatch = 0,
    // An offset is below the offset before it.
    OffsetsOutOfOrder = 1,
    // The last offset is past the count of the elements.
    OffsetPastEnd = 2,
};

// The check of the offsets of results segments of a run of elements
// elements: the offsets hold one more element than the results, they do not
// decrease, and the last one is at most the count of the elements.
// mint_checked_segments makes this check.  Complexity: O(S).
[[nodiscard]] constexpr Result<Unit, SegmentError>
check_segment_offsets(std::size_t elements, View<std::size_t const> offsets, std::size_t results) noexcept {
    if (offsets.size() != results + 1) return err(SegmentError::CountMismatch);
    std::size_t const* const offset = first_of_(detail::BaseLayerRead{}, offsets);
    for (std::size_t segment = 0; segment < results; ++segment) {
        if (offset[segment + 1] < offset[segment]) return err(SegmentError::OffsetsOutOfOrder);
    }
    if (offset[results] > elements) return err(SegmentError::OffsetPastEnd);
    return Unit{};
}

// An output of the segments or of a range of grains: a ViewMut of the
// elements T, which the class holds as the one writer of its elements.
template <class Out, class T>
concept GrainOutput =
    requires { typename Out::brand_type; } && std::same_as<Out, ViewMut<T, typename Out::brand_type, Out::extent>>;

// The arguments of a mint of the segments: a value of a tree, and an output
// of its elements that moves into the segments.
template <class T, class Out>
concept SegmentParts = TreeValue<T> && GrainOutput<Out, T>;

template <class T, class Out>
    requires SegmentParts<T, Out>
class CheckedSegments;

// The mint and the body of the split of the segments (the definitions
// below).  CheckedSegments names them as friends, so these declarations stand
// before the class.
template <class T, class Out>
    requires SegmentParts<T, Out>
[[nodiscard]] constexpr Result<CheckedSegments<T, Out>, SegmentError>
mint_checked_segments(View<T const> elements, View<std::size_t const> offsets, Out&& outputs) noexcept;

namespace detail {

// The Parts parts of the segments at the cuts of a rule: the body of split_by
// of the segments below, which is its one caller (the definition below).
template <std::size_t Parts, class T, class Out, class Rule>
[[nodiscard]] constexpr auto split_segments_by_(CheckedSegments<T, Out>&& whole, Rule rule) noexcept;

}  // namespace detail

// The parts of checked segments that a frame keeps, such as the runner of a
// loop of cuts of fixy/concurrent/Spawn.h: the run of the elements, the start
// of each segment, the end of the last segment, and the run of the output,
// which the segments gave up.
template <class T>
struct FrameSegments {
    View<T const> elements{};
    View<std::size_t const> starts{};
    std::size_t end = 0;
    View<T> out{};
};

namespace detail {

// The doors of a frame that keeps checked segments and lends a part of them
// to one body at a time (the definitions below).  The key of a frame door
// gates each one.  take_segments_for_frame_ gives the parts of whole, which
// whole gives up, so the frame is the one holder of the output.
// frame_segments_part_ gives the segments [first, end) of such parts, for
// first <= end <= the count of the segments, with the part of the output as a
// ViewMut of Brand: the frame lends parts of segments that no other part
// holds, so no two lent parts share an element of the output.
template <class T, class Out>
[[nodiscard]] constexpr FrameSegments<T> take_segments_for_frame_(FrameKey const& key,
                                                                  CheckedSegments<T, Out>&& whole) noexcept;
template <class Brand, class T>
[[nodiscard]] constexpr CheckedSegments<T, ViewMut<T, Brand>>
frame_segments_part_(FrameKey const& key, FrameSegments<T> const& kept, std::size_t first, std::size_t end) noexcept;

}  // namespace detail

// The segments of a run of elements with the output of each segment: segment
// s holds the elements [start(s), start(s + 1)) of the run, and the last
// segment ends at end().  The starts do not decrease, the end is at least the
// last start and at most the count of the run, and the output holds one value
// for each segment.  The class holds its run, so no View of another run pairs
// with its offsets, and a door that takes it checks nothing.
//
// Its constructor is private.  mint_checked_segments checks the offsets of a
// caller one time and gives a SegmentError.  split_by cuts the segments into
// parts at the cuts of a rule: each part holds the starts and the outputs of
// its segments, and the start of the next segment, or the end, as its end.  So
// each part keeps each fact, and a parallel form cuts the segments with no
// second check.
template <class T, class Out>
    requires SegmentParts<T, Out>
class [[nodiscard]] CheckedSegments final {
    View<T const> elements_;
    View<std::size_t const> starts_;
    ElementCount end_;
    Out out_;

    constexpr CheckedSegments(View<T const> elements, View<std::size_t const> starts, ElementCount end,
                              Out&& out) noexcept
        : elements_{elements}, starts_{starts}, end_{end}, out_{static_cast<Out&&>(out)} {}

    template <class U, class O>
        requires SegmentParts<U, O>
    friend constexpr auto mint_checked_segments(View<U const> elements, View<std::size_t const> offsets,
                                                O&& outputs) noexcept -> Result<CheckedSegments<U, O>, SegmentError>;
    template <std::size_t Parts, class U, class O, class Rule>
    friend constexpr auto detail::split_segments_by_(CheckedSegments<U, O>&& whole, Rule rule) noexcept;
    template <class U, class O>
    friend constexpr FrameSegments<U> detail::take_segments_for_frame_(detail::FrameKey const& key,
                                                                       CheckedSegments<U, O>&& whole) noexcept;
    template <class OtherBrand, class U>
    friend constexpr CheckedSegments<U, ViewMut<U, OtherBrand>>
    detail::frame_segments_part_(detail::FrameKey const& key, FrameSegments<U> const& kept, std::size_t first,
                                 std::size_t end) noexcept;

public:
    using element_type = T;
    using brand_type = typename Out::brand_type;

    // The run of the elements of the segments.
    [[nodiscard]] constexpr View<T const> elements() const noexcept { return elements_; }

    // The first offset of each segment, one for each segment.
    [[nodiscard]] constexpr View<std::size_t const> starts() const noexcept { return starts_; }

    // The offset after the last element of the last segment.
    [[nodiscard]] constexpr ElementCount end() const noexcept { return end_; }

    // The count of the segments, and of the values of the output.
    [[nodiscard]] constexpr std::size_t count() const noexcept { return starts_.size(); }

    // The elements of the output, for a read of its bytes, such as the
    // compare of a parallel loop.
    [[nodiscard]] constexpr View<T const> written() const& noexcept { return View<T const>{out_.view()}; }
    void written() const&& = delete("the elements of a temporary segments object dangle at the end of the full "
                                    "expression");

    // The output of the segments, which the door that takes them by value
    // writes.  The segments hold no output after the call.
    [[nodiscard]] constexpr Out take_out() && noexcept { return static_cast<Out&&>(out_); }
};

// The segments [offsets[s], offsets[s + 1]) of the elements, with one value of
// outputs for each segment.  Offsets that do not hold one more element than
// the outputs give CountMismatch, an offset below the offset before it gives
// OffsetsOutOfOrder, and a last offset past the elements gives OffsetPastEnd
// (check_segment_offsets).  Complexity: O(S).
template <class T, class Out>
    requires SegmentParts<T, Out>
[[nodiscard]] constexpr Result<CheckedSegments<T, Out>, SegmentError>
mint_checked_segments(View<T const> elements, View<std::size_t const> offsets, Out&& outputs) noexcept {
    std::size_t const count = outputs.size();
    CRUCIBLE_TRY(checked, check_segment_offsets(elements.size(), offsets, count));
    static_cast<void>(checked);
    ElementCount const end{first_of_(detail::BaseLayerRead{}, offsets)[count]};
    return CheckedSegments<T, Out>{elements, offsets.prefix_up_to(count), end, static_cast<Out&&>(outputs)};
}

// A named output binds to this twin, so the refusal gives its reason.  The
// segments are the one writer of their output.
template <class T, class Out>
    requires SegmentParts<T, std::remove_cvref_t<Out>> && std::is_lvalue_reference_v<Out>
void mint_checked_segments(View<T const> elements, View<std::size_t const> offsets, Out&& outputs) =
    delete("the segments are the one writer of their output: pass the output with std::move");

// The Parts parts of the segments at the cuts of rule, as split_by of a run
// cuts the starts and the outputs (foundation/core/Region.h): part p holds the
// segments [cut(p), cut(p + 1)), their outputs, and as its end the start of
// the segment cut(p + 1), or the end of whole for the last segment.  Each
// part keeps the facts of whole, so the split has no check.  The door
// consumes whole, so the parts are the writers of its output.  Complexity:
// O(Parts), and Parts - 1 calls of rule for each of the two splits.
namespace detail {

template <std::size_t Parts, class T, class Out, class Rule>
constexpr auto split_segments_by_(CheckedSegments<T, Out>&& whole, Rule rule) noexcept {
    using Part = CheckedSegments<T, ViewMut<T, typename Out::brand_type>>;
    View<T const> const elements = whole.elements_;
    std::size_t const end = whole.end_.raw();
    auto starts = split_by<Parts>(whole.starts_, rule);
    auto outs = split_by<Parts>(static_cast<Out&&>(whole.out_), rule);
    return [elements, end, starts, parts = std::move(outs)]<std::size_t... Positions>(
               std::index_sequence<Positions...> /*parts*/) mutable noexcept {
        View<std::size_t const> const firsts[Parts] = {starts.at(index<Positions>())...};
        // The end of a part is the first start of the next part that holds a
        // segment, or the end of whole.
        std::size_t ends[Parts]{};
        std::size_t next = end;
        for (std::size_t part = Parts; part > 0; --part) {
            ends[part - 1] = next;
            View<std::size_t const> const own = firsts[part - 1];
            if (own.size() != 0) next = first_of_(BaseLayerRead{}, own)[0];
        }
        return SplitParts<Part, Parts>{Part{elements, firsts[Positions], ElementCount{ends[Positions]},
                                            std::move(parts.at(index<Positions>()))}...};
    }(std::make_index_sequence<Parts>{});
}

}  // namespace detail

template <std::size_t Parts, class T, class Out, class Rule>
    requires SegmentParts<T, Out> && CutRule<Rule, Parts>
[[nodiscard]] constexpr SplitParts<CheckedSegments<T, ViewMut<T, typename Out::brand_type>>, Parts>
split_by(CheckedSegments<T, Out>&& whole, Rule const& rule) noexcept {
    return detail::split_segments_by_<Parts>(std::move(whole), rule);
}

namespace detail {

template <class T, class Out>
constexpr FrameSegments<T> take_segments_for_frame_(FrameKey const& /*key*/, CheckedSegments<T, Out>&& whole) noexcept {
    return FrameSegments<T>{.elements = whole.elements_,
                            .starts = whole.starts_,
                            .end = whole.end_.raw(),
                            .out = View<T>{take_run_(whole.out_)}};
}

// The part of segments [first, end) ends at the start of segment end, or at
// the end of the last segment, as a part of split_by ends.
template <class Brand, class T>
constexpr CheckedSegments<T, ViewMut<T, Brand>> frame_segments_part_(FrameKey const& key, FrameSegments<T> const& kept,
                                                                     std::size_t first, std::size_t end) noexcept {
    std::size_t const count = end - first;
    std::size_t const part_end = end < kept.starts.size() ? first_of_(BaseLayerRead{}, kept.starts)[end] : kept.end;
    return CheckedSegments<T, ViewMut<T, Brand>>{
        kept.elements, kept.starts.window(first, count).expect("the segments of a part lie in the segments"),
        ElementCount{part_end},
        ViewMut<T, Brand>{key, kept.out.window(first, count).expect("the outputs of a part lie in the output")}};
}

}  // namespace detail

namespace detail {

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sums of the count segments that start at starts and end at end
// into the sums from out: the loop of sum_segments_by_tree, its one caller.
// The loop takes the run of the sums with no brand, so the ViewMut of each
// brand, such as the part of each range of a parallel form, shares one
// instance of the loop.  The segments of the caller hold their facts.
template <class T>
void sum_segments_by_tree_(T const* first, std::size_t const* starts, std::size_t end, T* out,
                           std::size_t count) noexcept {
    for (std::size_t segment = 0; segment < count; ++segment) {
        std::size_t const stop = segment + 1 < count ? starts[segment + 1] : end;
        std::size_t const size = stop - starts[segment];
        out[segment] =
            size == 0 ? T{}
                      : fp::canonicalize_nan(sum_run_by_tree_<T, simd::native_lanes<T>>(first + starts[segment], size));
    }
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of each segment into its output: the output of segment s is
// the tree sum of its elements, and an empty segment gives +0.  The segments
// hold their facts, so the door checks nothing.  The sum makes no compare of
// the elements and the outputs: outputs cut from the run of the elements need
// a deliberate cut, and such outputs can overwrite an element before a later
// segment reads it.  Complexity: O(n + S).
template <class T, class Out>
    requires TreeSumElement<T>
void sum_segments_by_tree(CheckedSegments<T, Out> segments) noexcept {
    View<T const> const elements = segments.elements();
    View<std::size_t const> const starts = segments.starts();
    ElementCount const end = segments.end();
    Out sums = static_cast<CheckedSegments<T, Out>&&>(segments).take_out();
    detail::sum_segments_by_tree_(first_of_(detail::BaseLayerRead{}, elements),
                                  first_of_(detail::BaseLayerRead{}, starts), end.raw(),
                                  first_of_(detail::BaseLayerRead{}, sums), sums.size());
}

// The tree sum of each segment: sums[s] is the tree sum of the elements
// [offsets[s], offsets[s + 1]), and an empty segment gives +0.  The offsets
// hold one more element than the sums, they do not decrease, and the last one
// is at most the count of the elements.  Else the call gives the SegmentError
// of mint_checked_segments and writes nothing.  Complexity: O(n + S).
template <class T, class Brand, std::size_t Extent>
    requires TreeSumElement<T>
[[nodiscard]] Result<Unit, SegmentError> sum_segments_by_tree(View<T const> elements, View<std::size_t const> offsets,
                                                              ViewMut<T, Brand, Extent> sums) noexcept {
    CRUCIBLE_TRY(segments, mint_checked_segments(elements, offsets, std::move(sums)));
    sum_segments_by_tree(std::move(segments));
    return Unit{};
}

}  // namespace CRUCIBLE_SIMD_TARGET

// The tree of each segment with the combine of the caller into its output:
// the output of segment s is the tree of its elements, and an empty segment
// gives empty.  The segments hold their facts, so the door checks nothing.
// Complexity: O(n + S) combines.
template <class T, class Out, class Combine>
    requires TreeValue<T> && TreeCombine<Combine, T> && std::is_nothrow_copy_assignable_v<T>
constexpr void reduce_segments_by_tree(CheckedSegments<T, Out> segments, T const& empty, Combine combine) noexcept {
    ::foundation::linear::lend_kept(combine);
    T const* const first = first_of_(detail::BaseLayerRead{}, segments.elements());
    View<std::size_t const> const starts_view = segments.starts();
    std::size_t const* const starts = first_of_(detail::BaseLayerRead{}, starts_view);
    std::size_t const end = segments.end().raw();
    Out results = static_cast<CheckedSegments<T, Out>&&>(segments).take_out();
    T* const out = first_of_(detail::BaseLayerRead{}, results);
    std::size_t const count = results.size();
    for (std::size_t segment = 0; segment < count; ++segment) {
        std::size_t const stop = segment + 1 < count ? starts[segment + 1] : end;
        std::size_t const size = stop - starts[segment];
        out[segment] =
            size == 0 ? empty
                      : detail::tree_of_leaves_<detail::TreeLeaves::Blocked, T>(
                            detail::RunLeaves<T>{first + starts[segment]}, size, detail::CombineAt<Combine>{&combine});
    }
}

template <class T, class Out, class Combine>
    requires LinearTreeCombine<Combine, T>
void reduce_segments_by_tree(CheckedSegments<T, Out> segments, T const& empty,
                             Combine combine) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, class Out, class Combine>
    requires StoringTreeCombine<Combine, T>
void reduce_segments_by_tree(CheckedSegments<T, Out> segments, T const& empty,
                             Combine combine) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
template <class T, class Out, class Combine>
    requires WritingTreeCombine<Combine, T>
void reduce_segments_by_tree(CheckedSegments<T, Out> segments, T const& empty,
                             Combine combine) = delete(CRUCIBLE_WRITING_COMBINE_REFUSAL);

// The tree of each segment with the combine of the caller: results[s] is the
// tree of the elements [offsets[s], offsets[s + 1]), and an empty segment
// gives empty.  The offsets obey the rules of sum_segments_by_tree, else the
// call gives the SegmentError and writes nothing.  Complexity: O(n + S)
// combines.
template <class T, class Brand, std::size_t Extent, class Combine>
    requires TreeValue<T> && TreeCombine<Combine, T> && std::is_nothrow_copy_assignable_v<T>
[[nodiscard]] constexpr Result<Unit, SegmentError>
reduce_segments_by_tree(View<T const> elements, View<std::size_t const> offsets, ViewMut<T, Brand, Extent> results,
                        T const& empty, Combine combine) noexcept {
    ::foundation::linear::lend_kept(combine);
    CRUCIBLE_TRY(segments, mint_checked_segments(elements, offsets, std::move(results)));
    reduce_segments_by_tree(std::move(segments), empty, static_cast<Combine&&>(combine));
    return Unit{};
}

template <class T, class Brand, std::size_t Extent, class Combine>
    requires LinearTreeCombine<Combine, T>
void reduce_segments_by_tree(View<T const> elements, View<std::size_t const> offsets, ViewMut<T, Brand, Extent> results,
                             T const& empty, Combine combine) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, class Brand, std::size_t Extent, class Combine>
    requires StoringTreeCombine<Combine, T>
void reduce_segments_by_tree(View<T const> elements, View<std::size_t const> offsets, ViewMut<T, Brand, Extent> results,
                             T const& empty, Combine combine) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
template <class T, class Brand, std::size_t Extent, class Combine>
    requires WritingTreeCombine<Combine, T>
void reduce_segments_by_tree(View<T const> elements, View<std::size_t const> offsets, ViewMut<T, Brand, Extent> results,
                             T const& empty, Combine combine) = delete(CRUCIBLE_WRITING_COMBINE_REFUSAL);

// ── The split into grains ───────────────────────────────────────────────

// The count of the grains of a run of count elements: each grain holds Grain
// elements, and the last grain holds the rest.
template <std::size_t Grain>
    requires TreeGrain<Grain>
[[nodiscard]] constexpr std::size_t count_tree_grains(std::size_t count) noexcept {
    return count / Grain + (count % Grain != 0 ? 1 : 0);
}

// The number of a grain in its run: grain g holds the elements [g * Grain,
// (g + 1) * Grain) of the run, and the last grain holds the rest.
using GrainId = Id<struct GrainTag, std::size_t>;

// The error of a range of grains that a caller gives.
enum class GrainError : std::uint8_t {
    // A grain of the range is past the grains of its run.
    RangePastGrains = 0,
    // The output holds another count than its range: one value for each
    // grain, or one value for each element of the grains of a scan.
    OutputCountMismatch = 1,
    // The second run of a product range holds another count than the first.
    RunCountMismatch = 2,
    // The output of a scan range shares some elements with the elements of
    // the grains of its run, and it is not their run.
    PartialOverlap = 3,
    // A loop has fewer grains than the ranges that wait on each other, so a body
    // could wait for a range that does not exist (for_each_grain_range and
    // for_each_cut of fixy/concurrent/Spawn.h).
    FewerGrainsThanRanges = 4,
};

// The inputs of a range of grains.
enum class GrainInputs : std::uint8_t {
    // One run: the sum and the reduce of each grain.
    Run = 0,
    // Two runs of one count: the dot product of each grain.
    RunPair = 1,
    // A run and the carry of each grain: the scan of each grain.
    RunAndCarries = 2,
};

// The plan of a loop over the units of a run, cut into whole grains of Grain
// units: grain g holds the units [g * Grain, (g + 1) * Grain), and the last
// grain holds the rest.  The plan holds the count of the units, the one
// source of the count of its grains.
template <std::size_t Grain>
    requires TreeGrain<Grain>
class GrainPlan final {
    ElementCount units_;

public:
    constexpr explicit GrainPlan(ElementCount units) noexcept : units_{units} {}

    // The count of the units of the run.
    [[nodiscard]] constexpr ElementCount units() const noexcept { return units_; }

    // The count of the grains of the units.  Complexity: O(1).
    [[nodiscard]] constexpr std::size_t grain_count() const noexcept { return count_tree_grains<Grain>(units_.raw()); }
};

// The role of the carries of a scan range (foundation/core/Side.h).
namespace side {

// The carry of each grain of a scan range, a View of one element for each
// grain of the range.
struct Carries final {};

}  // namespace side

// The arguments of a mint of a range of grains: a grain of a power of two,
// and an output that moves into the range.
template <std::size_t Grain, class T, class Out>
concept GrainRangeParts = TreeGrain<Grain> && GrainOutput<Out, T>;

template <GrainInputs Inputs, std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, Out>
class GrainRange;

// The door of the runner of a grain loop to the constructor of a range
// (fixy/concurrent/Spawn.h holds the definition).  GrainRange names it as a
// friend, so this declaration stands before the range.
class GrainRangeKeyDoor;

// The three mints of a range (the definitions below).  GrainRange names them
// as friends, so these declarations stand before the range.
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, Out>
[[nodiscard]] constexpr Result<GrainRange<GrainInputs::Run, Grain, T, Out>, GrainError>
mint_grain_range(View<T const> run, GrainId first, Out&& partials) noexcept;
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, Out>
[[nodiscard]] constexpr Result<GrainRange<GrainInputs::RunPair, Grain, T, Out>, GrainError>
mint_product_grain_range(View<T const> left, View<T const> right, GrainId first, Out&& partials) noexcept;
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, Out>
[[nodiscard]] constexpr Result<GrainRange<GrainInputs::RunAndCarries, Grain, T, Out>, GrainError>
mint_scan_grain_range(View<T const> in, GrainId first, Side<side::Carries, View<T const>> carries, Out&& out) noexcept;

// A range of grains of one run: the grains [first, first + grain_count()) of
// the count_tree_grains<Grain>(run().size()) grains of the run, with the
// inputs of the kind Inputs and the output of the range.  The output of a
// sum, a reduce or a dot product holds one value for each grain of the range,
// and the output of a scan holds one value for each element of the grains of
// the range.  The second run is the right run of a dot product, of the count
// of the run, or the carry of each grain of a scan.
//
// The range holds its run, so no View of another run pairs with its grains,
// and a door that takes a range checks nothing.  Its constructor is private.
// mint_grain_range, mint_product_grain_range and mint_scan_grain_range check
// the range of a caller one time and give a GrainError.  GrainRangeKeyDoor
// gives the ranges of the cut of a parallel loop, whose runner checks the
// plan, the run and each output one time for each call.
template <GrainInputs Inputs, std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, Out>
class [[nodiscard]] GrainRange final {
    View<T const> run_;
    View<T const> second_;
    GrainId first_;
    Out out_;

    constexpr GrainRange(View<T const> run, View<T const> second, GrainId first, Out&& out) noexcept
        : run_{run}, second_{second}, first_{first}, out_{static_cast<Out&&>(out)} {}

    friend class GrainRangeKeyDoor;
    template <std::size_t G, class U, class O>
        requires GrainRangeParts<G, U, O>
    friend constexpr Result<GrainRange<GrainInputs::Run, G, U, O>, GrainError>
    mint_grain_range(View<U const> run, GrainId first, O&& partials) noexcept;
    template <std::size_t G, class U, class O>
        requires GrainRangeParts<G, U, O>
    friend constexpr Result<GrainRange<GrainInputs::RunPair, G, U, O>, GrainError>
    mint_product_grain_range(View<U const> left, View<U const> right, GrainId first, O&& partials) noexcept;
    template <std::size_t G, class U, class O>
        requires GrainRangeParts<G, U, O>
    friend constexpr Result<GrainRange<GrainInputs::RunAndCarries, G, U, O>, GrainError>
    mint_scan_grain_range(View<U const> in, GrainId first, Side<side::Carries, View<U const>> carries,
                          O&& out) noexcept;

public:
    // The run of the grains.
    [[nodiscard]] constexpr View<T const> run() const noexcept { return run_; }

    // The right run of a dot product, or the carries of a scan.  A sum and a
    // reduce have no second run.
    [[nodiscard]] constexpr View<T const> second() const noexcept
        requires(Inputs != GrainInputs::Run)
    {
        return second_;
    }

    // The first grain of the range.
    [[nodiscard]] constexpr GrainId first() const noexcept { return first_; }

    // The count of the grains of the range.
    [[nodiscard]] constexpr std::size_t grain_count() const noexcept {
        if constexpr (Inputs == GrainInputs::RunAndCarries) {
            return second_.size();
        } else {
            return out_.size();
        }
    }

    // The output of the range, which the door that takes the range by value
    // writes.  The range holds no output after the call.
    [[nodiscard]] constexpr Out take_out() && noexcept { return static_cast<Out&&>(out_); }
};

// A named output binds to these twins, so the refusal gives its reason.  The
// range is the one writer of its output.
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, std::remove_cvref_t<Out>> && std::is_lvalue_reference_v<Out>
void mint_grain_range(View<T const> run, GrainId first, Out&& partials) =
    delete("a range of grains is the one writer of its output: pass the output with std::move");
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, std::remove_cvref_t<Out>> && std::is_lvalue_reference_v<Out>
void mint_product_grain_range(View<T const> left, View<T const> right, GrainId first, Out&& partials) =
    delete("a range of grains is the one writer of its output: pass the output with std::move");
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, std::remove_cvref_t<Out>> && std::is_lvalue_reference_v<Out>
void mint_scan_grain_range(View<T const> in, GrainId first, Side<side::Carries, View<T const>> carries, Out&& out) =
    delete("a range of grains is the one writer of its output: pass the output with std::move");

namespace detail {

// True when the grains [first, first + count) are grains of a run of units
// elements.  Complexity: O(1).
template <std::size_t Grain>
[[nodiscard]] constexpr bool holds_grains_(std::size_t units, GrainId first, std::size_t count) noexcept {
    std::size_t const grains = count_tree_grains<Grain>(units);
    return first.raw() <= grains && count <= grains - first.raw();
}

// The count of the elements of the grains [first, first + count) of a run of
// units elements, for a range that holds_grains_ admits.  Complexity: O(1).
template <std::size_t Grain>
[[nodiscard]] constexpr std::size_t count_grain_elements_(std::size_t units, GrainId first,
                                                          std::size_t count) noexcept {
    std::size_t const begin = first.raw() * Grain;
    std::size_t const limit = (first.raw() + count) * Grain;
    std::size_t const end = limit < units ? limit : units;
    return end > begin ? end - begin : 0;
}

}  // namespace detail

// The range of the grains [first, first + partials.size()) of run, with one
// partial for each grain.  A grain past the grains of the run gives
// RangePastGrains.  Complexity: O(1).
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, Out>
[[nodiscard]] constexpr Result<GrainRange<GrainInputs::Run, Grain, T, Out>, GrainError>
mint_grain_range(View<T const> run, GrainId first, Out&& partials) noexcept {
    if (!detail::holds_grains_<Grain>(run.size(), first, partials.size())) return err(GrainError::RangePastGrains);
    return GrainRange<GrainInputs::Run, Grain, T, Out>{run, View<T const>{}, first, static_cast<Out&&>(partials)};
}

// The range of the grains [first, first + partials.size()) of the products
// left[i] * right[i], with one partial for each grain.  The two runs can swap
// with no change of a bit, because each product commutes.  Two runs of
// different counts give RunCountMismatch, and a grain past the grains of the
// runs gives RangePastGrains.  Complexity: O(1).
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, Out>
[[nodiscard]] constexpr Result<GrainRange<GrainInputs::RunPair, Grain, T, Out>, GrainError>
mint_product_grain_range(View<T const> left, View<T const> right, GrainId first, Out&& partials) noexcept {
    if (left.size() != right.size()) return err(GrainError::RunCountMismatch);
    if (!detail::holds_grains_<Grain>(left.size(), first, partials.size())) return err(GrainError::RangePastGrains);
    return GrainRange<GrainInputs::RunPair, Grain, T, Out>{left, right, first, static_cast<Out&&>(partials)};
}

// The range of the grains [first, first + carries count) of in, for a scan:
// carries holds the carry F(g * Grain) of each grain g of the range (the
// grains of foundation/core/Scan.h), and out holds the outputs of the elements
// of these grains.  out can be the run of these elements, because the scan of
// each element reads it before it writes it.  A grain past the grains of in
// gives RangePastGrains, an output of another count gives
// OutputCountMismatch, and an output that shares some of these elements and
// is not their run gives PartialOverlap.  Complexity: O(1).
template <std::size_t Grain, class T, class Out>
    requires GrainRangeParts<Grain, T, Out>
[[nodiscard]] constexpr Result<GrainRange<GrainInputs::RunAndCarries, Grain, T, Out>, GrainError>
mint_scan_grain_range(View<T const> in, GrainId first, Side<side::Carries, View<T const>> carries, Out&& out) noexcept {
    View<T const> const carried = carries.value();
    if (!detail::holds_grains_<Grain>(in.size(), first, carried.size())) return err(GrainError::RangePastGrains);
    std::size_t const elements = detail::count_grain_elements_<Grain>(in.size(), first, carried.size());
    if (out.size() != elements) return err(GrainError::OutputCountMismatch);
    // A range of no element can start past the run, and it overlaps nothing.
    std::size_t const begin = elements == 0 ? 0 : first.raw() * Grain;
    if (detail::is_partial_overlap_(first_of_(detail::BaseLayerRead{}, in) + begin,
                                    first_of_(detail::BaseLayerRead{}, out), elements)) {
        return err(GrainError::PartialOverlap);
    }
    return GrainRange<GrainInputs::RunAndCarries, Grain, T, Out>{in, carried, first, static_cast<Out&&>(out)};
}

namespace detail {

// The tree of each grain of the range with the combine of the caller into the
// partials partials from out: the loop of reduce_grains_by_tree, its one
// caller.  The loop takes the run of the partials with no brand, so the
// ViewMut of each brand, such as the ViewMut of each shard of a parallel form,
// shares one instance of the loop.  The range of the caller holds the grains
// of the run.
template <std::size_t Grain, class T, class Combine>
constexpr void reduce_grains_by_tree_(View<T const> elements, std::size_t first_grain, T* out, std::size_t partials,
                                      Combine const& combine) noexcept {
    std::size_t const count = elements.size();
    T const* const first = first_of_(BaseLayerRead{}, elements);
    for (std::size_t index = 0; index < partials; ++index) {
        std::size_t const start = (first_grain + index) * Grain;
        std::size_t const size = count - start < Grain ? count - start : Grain;
        out[index] =
            tree_of_leaves_<TreeLeaves::Blocked, T>(RunLeaves<T>{first + start}, size, CombineAt<Combine>{&combine});
    }
}

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of each grain of the range into the partials partials from
// out, over the vector leaves of a run of count leaves (the leaves of
// tree_vector_run_): the loop of the sum grain doors, as
// reduce_grains_by_tree_ is the loop of reduce_grains_by_tree.  The leaves of
// the run of elements give the grains of sum_grains_by_tree.  Each grain is a
// node of the tree of the run of leaves, so the tree of the partials is the
// tree of the run.  The range of the caller holds the grains of the run.
template <std::size_t Grain, class T, class Leaves>
void sum_grains_by_tree_(Leaves leaves, std::size_t count, std::size_t first_grain, T* out,
                         std::size_t partials) noexcept {
    for (std::size_t index = 0; index < partials; ++index) {
        std::size_t const start = (first_grain + index) * Grain;
        std::size_t const size = count - start < Grain ? count - start : Grain;
        out[index] = fp::canonicalize_nan(tree_vector_run_<T, simd::native_lanes<T>>(leaves.after(start), size));
    }
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of each grain of the range: partial i is the tree sum of the
// grain first + i of the run.  The tree sum of all the partials of the run is
// then the tree sum of the run, so sum_by_tree of the partials gives it.  The
// range holds its grains, so the door checks nothing.  Complexity: O(Grain)
// for each partial.
template <std::size_t Grain, class T, class Out>
    requires TreeSumElement<T>
void sum_grains_by_tree(GrainRange<GrainInputs::Run, Grain, T, Out> range) noexcept {
    View<T const> const run = range.run();
    GrainId const first = range.first();
    Out partials = static_cast<GrainRange<GrainInputs::Run, Grain, T, Out>&&>(range).take_out();
    detail::sum_grains_by_tree_<Grain, T>(
        detail::RunVectorLeaves<T, simd::native_lanes<T>>{first_of_(detail::BaseLayerRead{}, run)}, run.size(),
        first.raw(), first_of_(detail::BaseLayerRead{}, partials), partials.size());
}

}  // namespace CRUCIBLE_SIMD_TARGET

// The tree of each grain of the range with the combine of the caller: partial
// i is the tree of the grain first + i.  reduce_by_tree of all the partials of
// the run then gives the tree of the run.  The range holds its grains, so the
// door checks nothing.
template <std::size_t Grain, class T, class Out, class Combine>
    requires TreeValue<T> && TreeCombine<Combine, T> && std::is_nothrow_copy_assignable_v<T>
constexpr void reduce_grains_by_tree(GrainRange<GrainInputs::Run, Grain, T, Out> range, Combine combine) noexcept {
    ::foundation::linear::lend_kept(combine);
    View<T const> const run = range.run();
    GrainId const first = range.first();
    Out partials = static_cast<GrainRange<GrainInputs::Run, Grain, T, Out>&&>(range).take_out();
    detail::reduce_grains_by_tree_<Grain>(run, first.raw(), first_of_(detail::BaseLayerRead{}, partials),
                                          partials.size(), combine);
}

template <std::size_t Grain, class T, class Out, class Combine>
    requires LinearTreeCombine<Combine, T>
void reduce_grains_by_tree(GrainRange<GrainInputs::Run, Grain, T, Out> range,
                           Combine combine) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <std::size_t Grain, class T, class Out, class Combine>
    requires StoringTreeCombine<Combine, T>
void reduce_grains_by_tree(GrainRange<GrainInputs::Run, Grain, T, Out> range,
                           Combine combine) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
template <std::size_t Grain, class T, class Out, class Combine>
    requires WritingTreeCombine<Combine, T>
void reduce_grains_by_tree(GrainRange<GrainInputs::Run, Grain, T, Out> range,
                           Combine combine) = delete(CRUCIBLE_WRITING_COMBINE_REFUSAL);

// ── The plan of the tree ────────────────────────────────────────────────

// A node of a plan: leaf i is the node i, and step s of a plan of n leaves
// gives the node n + s.
enum class PlanNode : std::uint32_t {
};

// One combine of a plan: the node of the left operand and the node of the
// right operand.
struct TreeStep {
    PlanNode left{};
    PlanNode right{};

    [[nodiscard]] friend constexpr bool operator==(TreeStep const&, TreeStep const&) noexcept = default;
};

// The error of a plan.
enum class PlanError : std::uint8_t {
    // The counts of the steps, the leaves and the scratch do not agree.
    CountMismatch = 0,
    // A step reads a node that no earlier step or leaf gives.
    NodeNotReady = 1,
    // The plan has more leaves than a PlanNode can number.
    TooManyLeaves = 2,
};

// The largest count of the leaves of a plan: each node of a plan of n leaves
// is below 2n - 1, so the nodes fit a 32-bit PlanNode.
inline constexpr std::size_t max_plan_leaves = std::size_t{1} << 31;

namespace detail {

// Writes the steps of the tree of the count leaves from first_leaf, in post
// order, from the step next, and gives the node of the root.  A step comes
// after the steps of its two operands.
[[nodiscard]] constexpr PlanNode write_tree_plan_(TreeStep* steps, std::uint32_t leaves, std::uint32_t first_leaf,
                                                  std::uint32_t count, std::uint32_t& next) noexcept {
    if (count == 1) return PlanNode{first_leaf};
    std::uint32_t const split = bit_floor(count - 1u);
    PlanNode const left = write_tree_plan_(steps, leaves, first_leaf, split, next);
    PlanNode const right = write_tree_plan_(steps, leaves, first_leaf + split, count - split, next);
    steps[next] = TreeStep{left, right};
    PlanNode const node{leaves + next};
    ++next;
    return node;
}

}  // namespace detail

// Writes the tree of steps.size() + 1 leaves, by the rule of the order, as
// steps.size() combine steps.  Each step comes after the steps of its
// operands, and the last step gives the root.  A net check reads the plan as
// the specification of the order.  A plan of more than max_plan_leaves
// leaves gives TooManyLeaves and writes nothing.  Complexity: O(n).
template <class Brand, std::size_t Extent>
[[nodiscard]] constexpr Result<Unit, PlanError> write_tree_plan(ViewMut<TreeStep, Brand, Extent> steps) noexcept {
    if (steps.size() >= max_plan_leaves) return err(PlanError::TooManyLeaves);
    auto const leaves = static_cast<std::uint32_t>(steps.size() + 1);
    std::uint32_t next = 0;
    static_cast<void>(detail::write_tree_plan_(first_of_(detail::BaseLayerRead{}, steps), leaves, 0, leaves, next));
    return Unit{};
}

// The plan of the tree (the definition below).  ReduceFrameKeyDoor names it as
// a friend, so this declaration stands before the door.
template <std::size_t Leaves>
    requires(Leaves >= 2 && Leaves <= 4096)
[[nodiscard]] consteval FixedArray<TreeStep, Leaves - 1> plan_tree() noexcept;

// The door of the plan of the tree to the key of the frame doors (the doors
// of the owners above foundation/core/Frame.h).  Its one member is private,
// and plan_tree is its one friend.  The invariant: the plan reads the run of
// the FixedArray that it builds in its own frame and gives by value.  A home
// owner row of utils/rule-table.txt keeps this definition in this header.
class ReduceFrameKeyDoor final : ::foundation::NoObject<ReduceFrameKeyDoor> {
    template <std::size_t Leaves>
        requires(Leaves >= 2 && Leaves <= 4096)
    friend consteval auto ::foundation::core::plan_tree() noexcept -> FixedArray<TreeStep, Leaves - 1>;

    // The key of the frame doors, for the run of the array of the plan.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

// The plan of the tree of Leaves leaves, as a constant.  The plan writes its
// own array, so it calls the writer of write_tree_plan with no frame door.
template <std::size_t Leaves>
    requires(Leaves >= 2 && Leaves <= 4096)
[[nodiscard]] consteval FixedArray<TreeStep, Leaves - 1> plan_tree() noexcept {
    FixedArray<TreeStep, Leaves - 1> steps{};
    std::uint32_t next = 0;
    static_cast<void>(detail::write_tree_plan_(
        first_of_(detail::BaseLayerRead{}, frame_run_(ReduceFrameKeyDoor::key_(), steps)), Leaves, 0, Leaves, next));
    return steps;
}

// The value of a plan over the leaves, with the combine of the caller.  The
// scratch holds the value of each step.  The leaves hold one more element than
// the steps, and the scratch holds as many as the steps.  A step that reads a
// node of a later step gives NodeNotReady.  Complexity: O(steps) combines.
template <class T, class Brand, std::size_t Extent, class Combine>
    requires TreeValue<T> && TreeCombine<Combine, T> && std::is_nothrow_copy_assignable_v<T>
[[nodiscard]] constexpr Result<T, PlanError> evaluate_tree_plan(View<TreeStep const> steps, View<T const> leaves,
                                                                ViewMut<T, Brand, Extent> scratch,
                                                                Combine combine) noexcept {
    std::size_t const count = steps.size();
    if (leaves.size() != count + 1 || scratch.size() != count) return err(PlanError::CountMismatch);
    TreeStep const* const step = first_of_(detail::BaseLayerRead{}, steps);
    T const* const leaf = first_of_(detail::BaseLayerRead{}, leaves);
    T* const value = first_of_(detail::BaseLayerRead{}, scratch);
    std::size_t const leaf_count = count + 1;
    for (std::size_t index = 0; index < count; ++index) {
        auto const left = static_cast<std::size_t>(step[index].left);
        auto const right = static_cast<std::size_t>(step[index].right);
        if (left >= leaf_count + index || right >= leaf_count + index) return err(PlanError::NodeNotReady);
        T const& left_value = left < leaf_count ? leaf[left] : value[left - leaf_count];
        T const& right_value = right < leaf_count ? leaf[right] : value[right - leaf_count];
        value[index] = ::foundation::linear::call_lent(std::as_const(combine), left_value, right_value);
    }
    return count == 0 ? leaf[0] : value[count - 1];
}

template <class T, class Brand, std::size_t Extent, class Combine>
    requires LinearTreeCombine<Combine, T>
void evaluate_tree_plan(View<TreeStep const> steps, View<T const> leaves, ViewMut<T, Brand, Extent> scratch,
                        Combine combine) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, class Brand, std::size_t Extent, class Combine>
    requires StoringTreeCombine<Combine, T>
void evaluate_tree_plan(View<TreeStep const> steps, View<T const> leaves, ViewMut<T, Brand, Extent> scratch,
                        Combine combine) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
template <class T, class Brand, std::size_t Extent, class Combine>
    requires WritingTreeCombine<Combine, T>
void evaluate_tree_plan(View<TreeStep const> steps, View<T const> leaves, ViewMut<T, Brand, Extent> scratch,
                        Combine combine) = delete(CRUCIBLE_WRITING_COMBINE_REFUSAL);

}  // namespace foundation::core
