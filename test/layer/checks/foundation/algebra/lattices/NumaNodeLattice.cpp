// The compile-time checks of foundation/algebra/lattices/NumaNodeLattice.h.

#include <foundation/algebra/lattices/NumaNodeLattice.h>

#include <type_traits>

namespace foundation::algebra::lattices {

namespace detail::numa_node_lattice_self_test {

using ::foundation::os::NumaNodeId;

static_assert(Lattice<NumaNodeLattice>);
static_assert(BoundedLattice<NumaNodeLattice>);
static_assert(!UnboundedLattice<NumaNodeLattice>);
static_assert(!Semiring<NumaNodeLattice>);

// A claim is no node: a door that takes one node takes no claim, and a
// claim comes only from none(), any() and of(node).
static_assert(!std::is_convertible_v<NumaNodeClaim, NumaNodeId>);
static_assert(!std::is_constructible_v<NumaNodeId, NumaNodeClaim>);
static_assert(!std::is_convertible_v<NumaNodeId, NumaNodeClaim>);
static_assert(!std::is_default_constructible_v<NumaNodeClaim>);

consteval NumaNodeClaim claim_of(std::uint32_t raw) {
    return NumaNodeClaim::of(NumaNodeId::check(raw).expect("a node below the count"));
}

// Only the claim of one node gives a node.
static_assert(claim_of(7).node().is_some_and([](NumaNodeId node) { return node == NumaNodeId::constant<7>(); }));
static_assert(NumaNodeClaim::none().node().is_none() && NumaNodeClaim::any().node().is_none());
static_assert(claim_of(7) == claim_of(7) && claim_of(7) != claim_of(8));
static_assert(NumaNodeClaim::none() != claim_of(0) && NumaNodeClaim::any() != claim_of(0));

static_assert(NumaNodeLattice::leq(NumaNodeClaim::none(), claim_of(0)));
static_assert(NumaNodeLattice::leq(claim_of(42), NumaNodeClaim::any()));
static_assert(NumaNodeLattice::leq(claim_of(42), claim_of(42)));
static_assert(!NumaNodeLattice::leq(claim_of(0), claim_of(1)) && !NumaNodeLattice::leq(claim_of(1), claim_of(0)),
              "two claims of one node each are siblings: neither covers the other");
static_assert(!NumaNodeLattice::leq(NumaNodeClaim::any(), claim_of(0)));

static_assert(NumaNodeLattice::join(claim_of(0), claim_of(1)) == NumaNodeClaim::any());
static_assert(NumaNodeLattice::join(claim_of(0), NumaNodeClaim::none()) == claim_of(0));
static_assert(NumaNodeLattice::meet(claim_of(0), claim_of(1)) == NumaNodeClaim::none());
static_assert(NumaNodeLattice::meet(claim_of(0), NumaNodeClaim::any()) == claim_of(0));

// Three siblings with one top and one bottom are M3.  The distributive
// law fails on them, and this witness pins that shape.  It is why no
// distributivity check appears below, and a product lattice over this
// one inherits the failure.
[[nodiscard]] consteval bool is_not_distributive() noexcept {
    NumaNodeClaim const first = claim_of(0);
    NumaNodeClaim const second = claim_of(1);
    NumaNodeClaim const third = claim_of(2);
    NumaNodeClaim const lhs = NumaNodeLattice::meet(first, NumaNodeLattice::join(second, third));
    NumaNodeClaim const rhs =
        NumaNodeLattice::join(NumaNodeLattice::meet(first, second), NumaNodeLattice::meet(first, third));
    return lhs == claim_of(0) && rhs == NumaNodeClaim::none();
}
static_assert(is_not_distributive(), "NumaNodeLattice must keep its M3 shape.  If this fires, join or meet "
                                     "changed, and the order is no longer siblings between one bottom and one top.");

static_assert(verify_bounded_lattice_axioms_at<NumaNodeLattice>(NumaNodeClaim::none(), claim_of(2),
                                                                NumaNodeClaim::any()));
static_assert(verify_bounded_lattice_axioms_at<NumaNodeLattice>(claim_of(0), claim_of(1), claim_of(2)));
static_assert(verify_bounded_lattice_axioms_at<NumaNodeLattice>(claim_of(42), claim_of(42), claim_of(43)));
static_assert(verify_bounded_lattice_axioms_at<NumaNodeLattice>(NumaNodeClaim::none(), NumaNodeClaim::none(),
                                                                NumaNodeClaim::any()));
static_assert(verify_bounded_lattice_axioms_at<NumaNodeLattice>(claim_of(253), NumaNodeClaim::any(), claim_of(0)));

}  // namespace detail::numa_node_lattice_self_test

}  // namespace foundation::algebra::lattices
