// Negative-compile test.  This file must fail to compile.
//
// edges_incident_on writes the ids of the edges into the run of a frame, and
// it takes the ViewMut of the frame by value.  A ViewMut is the one writer of
// its run and does not copy.  So a call with the named ViewMut of the body
// does not compile: the caller passes std::move(run), and the body then
// holds no second writer of the run.

#include <crucible/topology/Discovery.h>
#include <fixy/Core.h>

namespace topology = crucible::topology;

int main() {
    ::fixy::ColdInitCtx const ctx{::foundation::effects::testing::init()};
    auto const snapshot = topology::mint_discovery_snapshot<1, 1>(ctx);
    return snapshot.with_graph(ctx, [](topology::TopologyGraph const& graph) noexcept {
        auto incident = ::fixy::mint_keyed(::fixy::fixed_array_owner<topology::EdgeId, 4>);
        return incident.with_mut([&graph](auto run) noexcept -> int {
            return static_cast<int>(
                graph.edges_incident_on(::fixy::mint_refined_constant<topology::named_id, topology::NodeId{0}>(), run));
        });
    });
}
