#pragma once

// Partial order over a claim on the NUMA nodes of the host: no node, one
// node, or each node (NumaNodeClaim).  The node is the one node type of the
// base, foundation::os::NumaNodeId of foundation/os/NumaNode.h, so a door
// that takes one node takes no claim, and no claim of each node reaches it.
//
// The claim of each node is the top, so leq(request, claim) reads "the claim
// covers the requested node".  Two claims of different nodes are siblings.
// Neither covers the other, their join is the claim of each node and their
// meet is the claim of no node.  Three siblings between one bottom and one
// top are the lattice M3, which is not distributive, and this header claims
// no more than a bounded lattice.
//
// The order does not see NUMA distance.  An order in which one node sits
// nearer to a second node than to a third is a different lattice, with a type
// of its own.  test/foundation/test_lattices_bands.cpp runs the lattice at run
// time.

#include <foundation/algebra/Lattice.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/os/NumaNode.h>

#include <cstdint>

namespace foundation::algebra::lattices {

// The kind of a claim on the nodes.
enum class NumaClaimKind : std::uint8_t {
    // No node.
    none,
    // One node.
    node,
    // Each node of the host.
    any,
};

// A claim on the nodes of the host.  A claim of one node holds its node.
class NumaNodeClaim final {
public:
    // The claim of no node.
    [[nodiscard]] static constexpr NumaNodeClaim none() noexcept { return NumaNodeClaim{NumaClaimKind::none}; }

    // The claim of each node.
    [[nodiscard]] static constexpr NumaNodeClaim any() noexcept { return NumaNodeClaim{NumaClaimKind::any}; }

    // The claim of one node.
    [[nodiscard]] static constexpr NumaNodeClaim of(::foundation::os::NumaNodeId node) noexcept {
        NumaNodeClaim claim{NumaClaimKind::node};
        claim.node_ = node;
        return claim;
    }

    [[nodiscard]] constexpr NumaClaimKind kind() const noexcept { return kind_; }

    // The node of a claim of one node, or no node for each other kind.  The
    // result is an Option<NumaNodeId>.  The definition follows the class, so
    // the Option is named only where this class is complete.
    [[nodiscard]] constexpr auto node() const noexcept;

    // Two claims are equal when their kinds are equal and, for the kind
    // node, their nodes are equal.
    [[nodiscard]] friend constexpr bool operator==(NumaNodeClaim const& left, NumaNodeClaim const& right) noexcept {
        if (left.kind_ != right.kind_) return false;
        return left.kind_ != NumaClaimKind::node || left.node_ == right.node_;
    }

private:
    constexpr explicit NumaNodeClaim(NumaClaimKind kind) noexcept : kind_{kind} {}

    NumaClaimKind kind_ = NumaClaimKind::none;
    ::foundation::os::NumaNodeId node_ = ::foundation::os::NumaNodeId::constant<0>();
};

constexpr auto NumaNodeClaim::node() const noexcept {
    using Result = ::foundation::core::Option<::foundation::os::NumaNodeId>;
    if (kind_ != NumaClaimKind::node) return Result{::foundation::core::none};
    return Result::some(node_);
}

// A claim that covers more requested nodes is the stronger claim.
struct NumaNodeLattice {
    using element_type = NumaNodeClaim;

    static constexpr ClaimOrientation claim_orientation = ClaimOrientation::stronger_is_higher;

    [[nodiscard]] static constexpr element_type bottom() noexcept { return NumaNodeClaim::none(); }
    [[nodiscard]] static constexpr element_type top() noexcept { return NumaNodeClaim::any(); }

    [[nodiscard]] static constexpr bool leq(element_type const& lower, element_type const& upper) noexcept {
        return lower == upper || lower.kind() == NumaClaimKind::none || upper.kind() == NumaClaimKind::any;
    }

    // Two siblings have nothing between them and the bounds, so their least
    // upper bound is the top and their greatest lower bound is the bottom.
    // The arguments swap with no change of the result.
    [[nodiscard]] static constexpr element_type join(element_type const& left, element_type const& right) noexcept {
        if (leq(left, right)) return right;
        if (leq(right, left)) return left;
        return top();
    }

    [[nodiscard]] static constexpr element_type meet(element_type const& left, element_type const& right) noexcept {
        if (leq(left, right)) return left;
        if (leq(right, left)) return right;
        return bottom();
    }

    [[nodiscard]] static consteval ::foundation::core::TextView name() noexcept { return "NumaNodeLattice"; }
};

}  // namespace foundation::algebra::lattices
