// Negative-compile test.  This file must fail to compile.
//
// A body writes the edges of the graph into a View of its caller, which the
// caller reads after the frame of the graph.  The View names the table of the
// snapshot, so a caller that keeps it past the snapshot reads ended memory.
// A body that stores a borrow outside the frame binds to the deleted store
// twin of with_graph.

#include <crucible/topology/Discovery.h>

#include <fixy/Ctx.h>

namespace topology = crucible::topology;

int main() {
    ::fixy::ColdInitCtx const ctx{::foundation::effects::testing::init()};
    ::fixy::View<topology::TopologyEdge const> kept{};
    {
        auto const snapshot = topology::mint_discovery_snapshot<1, 1>(ctx);
        snapshot.with_graph(ctx, [&kept](topology::TopologyGraph const& graph) noexcept { kept = graph.edges(); });
    }
    return static_cast<int>(kept.size());
}
