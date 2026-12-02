// Negative-compile test.  This file must fail to compile.
//
// A helper gives the nodes of the graph of its own snapshot.  The View of the
// result names the table of the snapshot, which ends at the return of the
// helper.  The result of a body of with_graph leaves the frame of the graph,
// so a body whose result holds a borrow binds to the deleted twin of the
// result.

#include <crucible/topology/Discovery.h>

#include <fixy/Ctx.h>

namespace topology = crucible::topology;
namespace cog = crucible::cog;

namespace {

[[nodiscard]] ::fixy::View<cog::CogIdentity const> discover_nodes(::fixy::ColdInitCtx const& ctx) {
    auto snapshot = topology::mint_discovery_snapshot<4, 4>(ctx);
    static_cast<void>(snapshot.add_node(topology::DiscoveryNodeFact{.uuid = cog::Uuid{7, 1}}).expect("room"));
    return snapshot.with_graph(ctx, [](topology::TopologyGraph const& graph) noexcept { return graph.nodes(); });
}

}  // namespace

int main() {
    ::fixy::ColdInitCtx const ctx{::foundation::effects::testing::init()};
    return static_cast<int>(discover_nodes(ctx).size());
}
