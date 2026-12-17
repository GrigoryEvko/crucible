// Negative-compile test.  This file must fail to compile.
//
// A door that takes one node takes no claim.  The claim of each node of the
// lattice names no node that memory can bind to, so it does not reach the
// placement of one node.
//
// Expected diagnostic: no conversion from the claim to a node.

#include <foundation/algebra/lattices/NumaNodeLattice.h>
#include <foundation/os/PageSource.h>

int main() {
    foundation::os::Placement const placement =
        foundation::os::Placement::on_node(foundation::algebra::lattices::NumaNodeClaim::any());
    return placement.kind() == foundation::os::PlacementKind::node ? 0 : 1;
}
