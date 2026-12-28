#pragma once

// The NUMA node of the host, and a set of nodes.
//
//   kMaxNumaNodes          the count of the node ids that the base names: the
//                          nodes 0 to 253
//   NumaNodeId             one node of the host, below kMaxNumaNodes.  An
//                          Option<NumaNodeId> has the width of the node, with
//                          the empty value kMaxNumaNodes
//     NumaNodeId{index}    the node of an Index<kMaxNumaNodes>, which proves
//                          its bound
//     check(raw)           the node of a number from outside, such as a file
//                          of sysfs or the answer of getcpu, or none at or
//                          past the count
//     constant<N>()        the node N of a constant
//     index(), raw()       the Index of the node, and its number
//   NumaNodeSet            a set of nodes: BitSet<kMaxNumaNodes, NumaNodeId>
//
// A node is no integer.  No constructor takes a number, so each node comes
// from a checked decode of a number from outside, from an Index or from a
// constant.  A field that can name no node is an Option<NumaNodeId>, so no
// door that takes one node gets a sentinel.  The claim of the lattice of
// foundation/algebra/lattices/NumaNodeLattice.h holds no node, one node or
// each node, in a type of its own.
//
// The kernel names a node below MAX_NUMNODES, at most 1024.  The base names
// the nodes 0 to 253, the capacity of the topology of fixy/os/Topology.h,
// which refuses a host with a node past it.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  It includes
// no system header.

#include <foundation/ByteSeal.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>

#include <compare>
#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The count of the node ids that the base names.
inline constexpr std::size_t kMaxNumaNodes = 254;

// One NUMA node of the host.  The word holds a number below kMaxNumaNodes,
// or kMaxNumaNodes in the empty value of an Option, which no node holds.
class NumaNodeId final {
public:
    using index_type = core::Index<kMaxNumaNodes>;

    // The node of an Index.  The Index proves the bound.
    constexpr explicit NumaNodeId(index_type index) noexcept
        : raw_{core::wrapping_narrow<std::uint32_t>(index.raw())} {}

    // The node of a number from outside, or none at or past kMaxNumaNodes.
    // The result is an Option<NumaNodeId>.  The definition follows the class,
    // so the Option is named only where this class is complete.
    [[nodiscard]] static constexpr auto check(std::uint64_t raw) noexcept;

    // The node N of a constant.
    template <std::size_t N>
        requires(N < kMaxNumaNodes)
    [[nodiscard]] static constexpr NumaNodeId constant() noexcept {
        return NumaNodeId{static_cast<std::uint32_t>(N)};
    }

    // The Index of the node.  The assume states the bound of the class as a plain
    // comparison, so the check below folds in the take of a large block of the
    // allocator.  With a predicate, as raw() of a Ranged has, GCC 16 adds
    // instructions to that take.
    [[nodiscard]] constexpr index_type index() const noexcept {
        std::uint32_t const value = raw_;
        [[assume(value < kMaxNumaNodes)]];
        return index_type::check(value).expect("a node lies below the count of the nodes");
    }

    [[nodiscard]] constexpr std::uint32_t raw() const noexcept { return raw_; }

    [[nodiscard]] friend constexpr bool operator==(NumaNodeId left, NumaNodeId right) noexcept {
        return left.raw_ == right.raw_;
    }
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(NumaNodeId left, NumaNodeId right) noexcept {
        return left.raw_ <=> right.raw_;
    }

    // The niche of an Option of a node (the niche protocol of
    // foundation/core/Choice.h): the word kMaxNumaNodes, which no node holds.
    [[nodiscard]] static constexpr NumaNodeId niche_empty(core::niche_key<NumaNodeId> const& /*key*/) noexcept {
        return NumaNodeId{static_cast<std::uint32_t>(kMaxNumaNodes)};
    }
    [[nodiscard]] constexpr bool is_niche_empty(core::niche_key<NumaNodeId> const& /*key*/) const noexcept {
        return raw_ == kMaxNumaNodes;
    }

private:
    constexpr explicit NumaNodeId(std::uint32_t raw) noexcept : raw_{raw} {}

    std::uint32_t raw_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

constexpr auto NumaNodeId::check(std::uint64_t raw) noexcept {
    using Result = core::Option<NumaNodeId>;
    if (raw >= kMaxNumaNodes) return Result{core::none};
    return Result::some(NumaNodeId{core::wrapping_narrow<std::uint32_t>(raw)});
}

// A set of nodes, one bit for each node id.
using NumaNodeSet = core::BitSet<kMaxNumaNodes, NumaNodeId>;

}  // namespace foundation::os
