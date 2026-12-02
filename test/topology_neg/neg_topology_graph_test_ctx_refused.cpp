// Negative-compile test.  This file must fail to compile.
//
// The graph of a snapshot is read at initialisation.  A test context carries
// no Init row, so it cannot open the frame door of the graph: a mock that read
// the graph for a contrived scenario would otherwise read the fleet's topology
// from a test thread.

#include <crucible/topology/Discovery.h>

#include <fixy/Ctx.h>

namespace topology = crucible::topology;

int main() {
    ::fixy::ColdInitCtx const init{::foundation::effects::testing::init()};
    auto const snapshot = topology::mint_discovery_snapshot<1, 1>(init);
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    return static_cast<int>(
        snapshot.with_graph(ctx, [](topology::TopologyGraph const& graph) noexcept { return graph.node_count(); }));
}
