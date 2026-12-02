// Negative-compile test.  This file must fail to compile.
//
// The frame door of the graph of a snapshot takes an execution context.  An
// int in the context slot, a placeholder left behind by a refactor or a count
// typed where the context belongs, is refused at the requires-clause, not deep
// inside the door.

#include <crucible/topology/Discovery.h>

#include <fixy/Ctx.h>

namespace topology = crucible::topology;

int main() {
    ::fixy::ColdInitCtx const ctx{::foundation::effects::testing::init()};
    auto const snapshot = topology::mint_discovery_snapshot<1, 1>(ctx);
    return static_cast<int>(
        snapshot.with_graph(int{0}, [](topology::TopologyGraph const& graph) noexcept { return graph.node_count(); }));
}
