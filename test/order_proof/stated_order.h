#pragma once

// The orders of the float operations that the headers of the library state,
// as code over an algebra.
//
// An algebra gives the nodes of an expression and the operations on them.  The
// values of value_algebra.h compute each operation, so a node is a float.  The
// terms of order_terms.h record each operation, so a node names an
// expression.  One text of an order then serves the run of a kernel and the
// proof of its machine code.  The text comes from the comments of the
// headers, and it shares no code with the library.
//
// An algebra A has these members:
//   A::Node                    a node, which copies
//   leaf(place)                the element of an input at a Place
//   zero()                     +0
//   add, subtract, multiply, divide(left, right)
//                              one operation with one round
//   fuse(left, right, addend)  left * right + addend with one round
//   is_nan(node)               true for a NaN
//   compare(left, right)       the Relation of two nodes
//   canonical_nan()            the canonical NaN of the element type

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

// The buffers of a call of a kernel.
enum class BufferKind : std::uint8_t {
    // The first, the second and the third input.
    First = 0,
    Second = 1,
    Third = 2,
    // An input of one element, such as a threshold.
    Scalar = 3,
    // The output.  An operation in place also reads it.
    Output = 4,
    // One run of a list of runs.
    Run = 5,
};

// The place of one element: its buffer, the number of the run for a buffer of
// the kind Run, and the position in the buffer.
struct Place {
    BufferKind buffer = BufferKind::First;
    std::uint32_t run = 0;
    std::uint32_t element = 0;

    [[nodiscard]] friend constexpr bool operator==(Place const&, Place const&) noexcept = default;
};

// The relation of two values.  A NaN gives Unordered.
enum class Relation : std::uint8_t {
    Less = 0,
    Equal = 1,
    Greater = 2,
    Unordered = 3,
};

// The tree of the order of foundation/core/Reduce.h over the count leaves
// from first, for a count of at least 1: a run splits at the largest power of
// two below its count, and the lower part is the left operand.  leaf(position)
// gives the node of a leaf.  Complexity: O(count) nodes, with a recursion of
// the depth of the tree.
template <class Algebra, class Leaf>
[[nodiscard]] typename Algebra::Node state_tree(Algebra& algebra, Leaf const& leaf, std::size_t first,
                                                std::size_t count) noexcept {
    if (count == 1) return leaf(first);
    std::size_t split = 1;
    while (split * 2 < count)
        split *= 2;
    typename Algebra::Node const left = state_tree(algebra, leaf, first, split);
    typename Algebra::Node const right = state_tree(algebra, leaf, first + split, count - split);
    return algebra.add(left, right);
}

// The prefix of the order of foundation/core/Scan.h: the count leaves from
// first divide into blocks of different powers of two, from the largest, and
// the trees of the blocks fold from the left, after the carry when there is
// one.  A count of zero gives the carry.  Complexity: O(count) nodes.
template <class Algebra, class Leaf>
[[nodiscard]] ::fixy::Option<typename Algebra::Node>
state_prefix(Algebra& algebra, Leaf const& leaf, std::size_t first, std::size_t count,
             ::fixy::Option<typename Algebra::Node> const& carry) noexcept {
    using Node = typename Algebra::Node;
    ::fixy::Option<Node> fold = carry;
    std::size_t begin = first;
    for (std::size_t block = ::fixy::bit_floor(count); block != 0; block /= 2) {
        if ((count & block) == 0) continue;
        Node const sum = state_tree(algebra, leaf, begin, block);
        fold =
            ::fixy::some(fold.match([&algebra, &sum](Node const& before) noexcept { return algebra.add(before, sum); },
                                    [&sum] noexcept { return sum; }));
        begin += block;
    }
    return fold;
}

// The output of a sum form: the canonical NaN for a NaN, and the node else.
template <class Algebra>
[[nodiscard]] typename Algebra::Node state_canonical(Algebra& algebra, typename Algebra::Node node) noexcept {
    return algebra.is_nan(node) ? algebra.canonical_nan() : node;
}

// The chains of a matrix product: the count leaves from first divide into
// chains of chain_leaves leaves.  The first leaf of a chain is a rounded
// product, and each later leaf is fused onto the chain.  The tree of the
// order then combines the chains.  left(position) and right(position) give
// the two factors of a leaf.  The count is a multiple of chain_leaves.
template <class Algebra, class Left, class Right>
[[nodiscard]] typename Algebra::Node state_fused_chains(Algebra& algebra, Left const& left, Right const& right,
                                                        std::size_t count, std::size_t chain_leaves) noexcept {
    using Node = typename Algebra::Node;
    auto const chain = [&algebra, &left, &right, chain_leaves](std::size_t number) noexcept {
        std::size_t const first = number * chain_leaves;
        Node sum = algebra.multiply(left(first), right(first));
        for (std::size_t position = first + 1; position < first + chain_leaves; ++position) {
            sum = algebra.fuse(left(position), right(position), sum);
        }
        return sum;
    };
    return state_tree(algebra, chain, 0, count / chain_leaves);
}

}  // namespace crucible::test::order
