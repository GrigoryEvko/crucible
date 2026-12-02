#pragma once

#include <crucible/cog/CogIdentity.h>
#include <crucible/cog/TargetCaps.h>
#include <crucible/topology/TopologyEdge.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace crucible::topology {

// The ids, the kinds of a link and TopologyEdge are in
// crucible/topology/TopologyEdge.h.

// The context of the frame door of a graph (DiscoverySnapshot::with_graph of
// crucible/topology/Discovery.h): a context with the Init row.
template <class Ctx>
concept CtxFitsTopologyGraph =
    ::foundation::effects::IsExecCtx<Ctx>
    && ::foundation::effects::CtxAdmits<Ctx, ::foundation::effects::Row<::foundation::effects::Effect::Init>>;

class TopologyGraphDoor;

// The nodes and the edges of a discovery snapshot, for one body of
// DiscoverySnapshot::with_graph.  The two views name the tables of the
// snapshot.  The door makes the graph as a local of its frame, and the graph
// does not copy or move, so no graph outlives the call of the door.
class TopologyGraph {
public:
    TopologyGraph(TopologyGraph const&) =
        delete("a graph views the tables of its snapshot, so a copy could outlive the call of with_graph");
    TopologyGraph(TopologyGraph&&) =
        delete("a graph views the tables of its snapshot, so a moved graph could outlive the call of with_graph");
    TopologyGraph& operator=(TopologyGraph const&) =
        delete("a graph views the tables of its snapshot, so a copy could outlive the call of with_graph");
    TopologyGraph& operator=(TopologyGraph&&) =
        delete("a graph views the tables of its snapshot, so a moved graph could outlive the call of with_graph");
    ~TopologyGraph() = default;

    [[nodiscard]] constexpr ::fixy::View<cog::CogIdentity const> nodes() const noexcept { return nodes_; }

    [[nodiscard]] constexpr ::fixy::View<TopologyEdge const> edges() const noexcept { return edges_; }

    [[nodiscard]] constexpr std::size_t node_count() const noexcept { return nodes_.size(); }

    [[nodiscard]] constexpr std::size_t edge_count() const noexcept { return edges_.size(); }

    // The nodes of the run, such as the children of an identity, or the empty
    // View when the run names a position past the node table.  Complexity:
    // O(1).
    [[nodiscard]] constexpr ::fixy::View<cog::CogIdentity const> nodes_in(NodeRun run) const noexcept {
        return nodes_.window(run.first.raw(), run.count.raw()).value_or(::fixy::View<cog::CogIdentity const>{});
    }

    // The edges of the run, such as the neighbor edges of an identity, or the
    // empty View when the run names a position past the edge table.
    // Complexity: O(1).
    [[nodiscard]] constexpr ::fixy::View<TopologyEdge const> edges_in(EdgeRun run) const noexcept {
        return edges_.window(run.first.raw(), run.count.raw()).value_or(::fixy::View<TopologyEdge const>{});
    }

    // A copy of the edge with the id, or no value.  Complexity: linear in
    // the edges.
    [[nodiscard]] constexpr ::fixy::Option<TopologyEdge> edge_by_id(EdgeId id) const noexcept {
        CRUCIBLE_PRE(!id.is_none());
        for (TopologyEdge const& edge : edges_) {
            if (edge.id == id) return ::fixy::some(edge);
        }
        return ::fixy::none;
    }

    // Writes the id of each edge whose peer is node into out, in the order
    // of the edges.  The return is the number of incident edges found, which
    // can exceed the number of ids written.  Each id past the end of out is
    // dropped.  Complexity: linear in the edges.
    template <class Brand, std::size_t Extent>
    [[nodiscard]] constexpr std::size_t edges_incident_on(NodeId node,
                                                          ::fixy::ViewMut<EdgeId, Brand, Extent> out) const noexcept {
        CRUCIBLE_PRE(!node.is_none());
        std::size_t found = 0;
        auto cursor = out.begin();
        auto const end = out.end();
        for (TopologyEdge const& edge : edges_) {
            if (edge.peer == node) {
                if (cursor != end) {
                    *cursor = edge.id;
                    ++cursor;
                }
                ++found;
            }
        }
        return found;
    }

private:
    // Only TopologyGraphDoor of crucible/topology/Discovery.h calls the
    // constructor, for the frame door of a snapshot.
    friend class TopologyGraphDoor;

    constexpr TopologyGraph(::fixy::View<cog::CogIdentity const> nodes, ::fixy::View<TopologyEdge const> edges) noexcept
        : nodes_{nodes}, edges_{edges} {}

    ::fixy::View<cog::CogIdentity const> nodes_{};
    ::fixy::View<TopologyEdge const> edges_{};
};

}  // namespace crucible::topology
