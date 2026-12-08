// Negative-compile test.  This file must fail to compile.
//
// edge_by_id takes a NamedEdgeId, an edge id that is not none.  An EdgeId
// can hold the none sentinel, so it does not convert, and the query does no
// check of the sentinel.

#include <crucible/topology/Discovery.h>
#include <fixy/Core.h>

namespace topology = crucible::topology;

int main() {
    ::fixy::ColdInitCtx const ctx{::foundation::effects::testing::init()};
    auto const snapshot = topology::mint_discovery_snapshot<1, 1>(ctx);
    return snapshot.with_graph(ctx, [](topology::TopologyGraph const& graph) noexcept -> int {
        return graph.edge_by_id(topology::EdgeId::none()).is_some() ? 1 : 0;
    });
}
