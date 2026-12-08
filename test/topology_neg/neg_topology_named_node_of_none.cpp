// Negative-compile test.  This file must fail to compile.
//
// A NamedNodeId holds a node id that is not none.  The constant mint runs
// the predicate in its constraint, so the none sentinel does not become a
// named node id.

#include <crucible/topology/TopologyEdge.h>
#include <fixy/Core.h>

namespace topology = crucible::topology;

int main() {
    constexpr topology::NamedNodeId named =
        ::fixy::mint_refined_constant<topology::named_id, topology::NodeId::none()>();
    return static_cast<int>(named.value().raw());
}
