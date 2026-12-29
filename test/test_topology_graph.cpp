// Assertions embedded in a header are only verified under the
// project's warning flags when some translation unit includes that
// header.  This file exists to be that translation unit for the
// topology graph.
//
// Every accessor is additionally called with arguments the compiler
// cannot fold, so that a wrong switch arm or a pointer-arithmetic
// slip shows on the runtime path and not only in the constant
// evaluator.

#include <crucible/topology/Discovery.h>
#include <crucible/topology/TopologyGraph.h>
#include <foundation/reflect/EnumName.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <bit>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace topology = crucible::topology;
namespace cog = crucible::cog;
namespace eff = ::fixy;

// The named edge id and the named node id of a constant position.
template <std::uint32_t Position>
[[nodiscard]] consteval topology::NamedEdgeId named_edge() noexcept {
    return ::fixy::mint_refined_constant<topology::named_id, topology::EdgeId{Position}>();
}
template <std::uint32_t Position>
[[nodiscard]] consteval topology::NamedNodeId named_node() noexcept {
    return ::fixy::mint_refined_constant<topology::named_id, topology::NodeId{Position}>();
}

// The log spelling of the three enums comes from reflection.  The pins
// hold the spellings a log reader matches on, and the counts the size of
// each enum; a new enumerator moves a count and fails here.
static void test_enum_names_come_from_reflection() {
    using ::foundation::reflect::enum_count;
    using ::fixy::enum_name_text;
    static_assert(enum_count<topology::LinkKind> == 13);
    static_assert(enum_count<topology::LinkLayer> == 3);
    static_assert(enum_count<topology::CongestionState> == 5);
    static_assert(enum_name_text(topology::LinkKind::AmdInfinityFabric) == "AmdInfinityFabric");
    static_assert(enum_name_text(topology::LinkLayer::L3) == "L3");
    static_assert(enum_name_text(topology::CongestionState::Saturated) == "Saturated");

    volatile auto kind = topology::LinkKind::RoceV2;
    CRUCIBLE_TEST_ASSERT(kTest, enum_name_text(static_cast<topology::LinkKind>(kind)) == ::fixy::TextView{"RoceV2"});
    ::fixy::check::pass(kTest, "  test_enum_names_come_from_reflection: PASSED\n");
}

// The mapping from link kind to layer is a partition, so every kind
// has exactly one answer and the table below is exhaustive.
static void test_link_layer_for_runtime() {
    using LK = topology::LinkKind;
    using LL = topology::LinkLayer;

    struct Pair {
        LK const kind;
        LL const expected;
    };
    constexpr Pair pairs[] = {
        {LK::Unknown, LL::Unknown},
        {LK::PciE, LL::L2},
        {LK::NvLink, LL::L2},
        {LK::NvSwitchPort, LL::L2},
        {LK::AmdInfinityFabric, LL::L2},
        {LK::CxlMem, LL::L2},
        {LK::CxlCache, LL::L2},
        {LK::QpiUpi, LL::L2},
        {LK::Cxio, LL::L2},
        {LK::Ethernet, LL::L3},
        {LK::Infiniband, LL::L3},
        {LK::RoceV2, LL::L3},
        {LK::Loopback, LL::L3},
    };

    for (auto const& p : pairs) {
        volatile auto v = p.kind;
        auto got = topology::link_layer_for(static_cast<topology::LinkKind>(v));
        CRUCIBLE_TEST_ASSERT(kTest, got == p.expected);
    }
    ::fixy::check::pass(kTest, "  test_link_layer_for_runtime:          PASSED\n");
}

static void test_edge_id_runtime() {
    volatile std::uint32_t raw = UINT32_MAX;
    topology::EdgeId none{static_cast<std::uint32_t>(raw)};
    CRUCIBLE_TEST_ASSERT(kTest, none.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, topology::EdgeId::none() == none);

    volatile std::uint32_t real_raw = 42;
    topology::EdgeId real{static_cast<std::uint32_t>(real_raw)};
    CRUCIBLE_TEST_ASSERT(kTest, !real.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, real.raw() == 42);

    // The comparison operators come from a defaulted three-way
    // comparison, so all three below resolve through one function.
    topology::EdgeId a{1}, b{2};
    CRUCIBLE_TEST_ASSERT(kTest, a < b);
    CRUCIBLE_TEST_ASSERT(kTest, b > a);
    CRUCIBLE_TEST_ASSERT(kTest, a != b);

    ::fixy::check::pass(kTest, "  test_edge_id_runtime:                 PASSED\n");
}

static void test_default_topology_edge() {
    static_assert([] {
        topology::TopologyEdge const zero{};
        return zero.id.is_none() && zero.kind == topology::LinkKind::Unknown
            && zero.state == topology::CongestionState::Healthy && zero.peer.is_none()
            && zero.bandwidth_bytes_per_sec.value() == 0 && zero.rtt_ns_p50.value() == 0 && zero.rtt_ns_p99.value() == 0
            && ::fixy::bit_cast<std::uint32_t>(zero.drop_rate.value()) == 0u;
    }());

    topology::TopologyEdge e{};
    CRUCIBLE_TEST_ASSERT(kTest, e.id.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, e.kind == topology::LinkKind::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, e.state == topology::CongestionState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, e.peer.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, e.bandwidth_bytes_per_sec.value() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, e.rtt_ns_p50.value() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, e.rtt_ns_p99.value() == 0);
    // Comparing the bits rather than the values, because comparing
    // floating-point values for equality is rejected outright.
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::bit_cast<std::uint32_t>(e.drop_rate.value()) == 0u);

    // The edge occupies exactly one cache line.
    static_assert(sizeof(topology::TopologyEdge) == 64);
    ::fixy::check::pass(kTest, "  test_default_topology_edge:           PASSED\n");
}

// The fact of a node of the kind with the serial in the two words of its uuid.
[[nodiscard]] static topology::DiscoveryNodeFact node_fact(std::uint64_t serial, cog::CogKind kind) {
    return topology::DiscoveryNodeFact{.uuid = cog::Uuid{serial, serial}, .kind = kind};
}

// The fact of an edge of the kind from one node to another.
[[nodiscard]] static topology::DiscoveryEdgeFact edge_fact(std::uint16_t from, std::uint16_t to,
                                                           topology::LinkKind kind) {
    return topology::DiscoveryEdgeFact{.from_node = from, .to_node = to, .kind = kind};
}

static void test_snapshot_graph_round_trip() {
    // Three nodes in a line, joined by two links.  Each link is stored
    // as a pair of half-edges, one per direction, which is where the
    // four edges come from.
    eff::ColdInitCtx ctx{::foundation::effects::testing::init()};
    auto snapshot = topology::mint_discovery_snapshot<4, 4>(ctx);
    static_cast<void>(snapshot.add_node(node_fact(1, cog::CogKind::Gpu)).expect("room for node 0"));
    static_cast<void>(snapshot.add_node(node_fact(2, cog::CogKind::NicPort)).expect("room for node 1"));
    static_cast<void>(snapshot.add_node(node_fact(3, cog::CogKind::NvSwitch)).expect("room for node 2"));

    topology::DiscoveryEdgeFact first = edge_fact(0, 1, topology::LinkKind::PciE);
    first.bandwidth_bytes_per_sec = std::uint64_t{32} * 1024 * 1024 * 1024;
    static_cast<void>(snapshot.add_edge(first).expect("room for edge 0"));
    static_cast<void>(snapshot.add_edge(edge_fact(1, 0, topology::LinkKind::PciE)).expect("room for edge 1"));
    static_cast<void>(snapshot.add_edge(edge_fact(1, 2, topology::LinkKind::Ethernet)).expect("room for edge 2"));
    static_cast<void>(snapshot.add_edge(edge_fact(2, 1, topology::LinkKind::Ethernet)).expect("room for edge 3"));

    bool const is_graph_read = snapshot.with_graph(ctx, [](topology::TopologyGraph const& g) noexcept {
        using ::fixy::index;
        volatile auto nc = g.node_count();
        volatile auto ec = g.edge_count();
        CRUCIBLE_TEST_ASSERT(kTest, nc == 3);
        CRUCIBLE_TEST_ASSERT(kTest, ec == 4);
        CRUCIBLE_TEST_ASSERT(kTest, g.nodes().size() == 3);
        CRUCIBLE_TEST_ASSERT(kTest, g.edges().size() == 4);

        topology::TopologyEdge const e0 = g.edge_by_id(named_edge<0>()).expect("the graph holds edge 0");
        CRUCIBLE_TEST_ASSERT(kTest, e0.kind == topology::LinkKind::PciE);
        CRUCIBLE_TEST_ASSERT(kTest, e0.peer == topology::NodeId{1});
        CRUCIBLE_TEST_ASSERT(kTest, e0.bandwidth_bytes_per_sec.value() == std::uint64_t{32} * 1024 * 1024 * 1024);

        topology::TopologyEdge const e3 = g.edge_by_id(named_edge<3>()).expect("the graph holds edge 3");
        CRUCIBLE_TEST_ASSERT(kTest, e3.peer == topology::NodeId{1});

        CRUCIBLE_TEST_ASSERT(kTest, g.edge_by_id(named_edge<42>()).is_none());

        auto incident = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<topology::EdgeId, 8>);
        auto found =
            incident.with_mut([&g](auto run) noexcept { return g.edges_incident_on(named_node<1>(), std::move(run)); });
        // The middle node is named as the far end of both links, once
        // from each side.
        CRUCIBLE_TEST_ASSERT(kTest, found == 2);
        CRUCIBLE_TEST_ASSERT(kTest, incident.read(index<0>()) == topology::EdgeId{0});
        CRUCIBLE_TEST_ASSERT(kTest, incident.read(index<1>()) == topology::EdgeId{3});

        auto found_on_end_node =
            incident.with_mut([&g](auto run) noexcept { return g.edges_incident_on(named_node<0>(), std::move(run)); });
        // An end node is named by one half-edge only.
        CRUCIBLE_TEST_ASSERT(kTest, found_on_end_node == 1);
        CRUCIBLE_TEST_ASSERT(kTest, incident.read(index<0>()) == topology::EdgeId{1});
        return true;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_graph_read);
    ::fixy::check::pass(kTest, "  test_snapshot_graph_round_trip:       PASSED\n");
}

// The graph of an empty snapshot reports no nodes and no edges, in the
// constant evaluator and at run time.
static void test_empty_topology_graph() {
    static_assert([] {
        eff::ColdInitCtx ctx{::foundation::effects::testing::init()};
        auto const snapshot = topology::mint_discovery_snapshot<1, 1>(ctx);
        return snapshot.with_graph(
            ctx, [](topology::TopologyGraph const& g) noexcept { return g.node_count() == 0 && g.edge_count() == 0; });
    }());

    eff::ColdInitCtx ctx{::foundation::effects::testing::init()};
    auto const snapshot = topology::mint_discovery_snapshot<1, 1>(ctx);
    bool const is_empty = snapshot.with_graph(ctx, [](topology::TopologyGraph const& g) noexcept {
        volatile auto nc = g.node_count();
        volatile auto ec = g.edge_count();
        return nc == 0 && ec == 0;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_empty);
    ::fixy::check::pass(kTest, "  test_empty_topology_graph:            PASSED\n");
}

// Each concept result is captured into a volatile so the compiler
// cannot fold the branch away and skip evaluating it.
static void test_ctx_fits_topology_graph_runtime() {
    volatile bool init_admits = topology::CtxFitsTopologyGraph<eff::ColdInitCtx>;
    volatile bool bg_admits = topology::CtxFitsTopologyGraph<eff::BgDrainCtx>;
    volatile bool test_admits = topology::CtxFitsTopologyGraph<eff::TestRunnerCtx>;
    volatile bool int_admits = topology::CtxFitsTopologyGraph<int>;

    // Only a context carrying the initialization effect is admitted.
    CRUCIBLE_TEST_ASSERT(kTest, init_admits);
    CRUCIBLE_TEST_ASSERT(kTest, !bg_admits);
    CRUCIBLE_TEST_ASSERT(kTest, !test_admits);
    // A type that is not a context at all is refused by the other
    // half of the gate.
    CRUCIBLE_TEST_ASSERT(kTest, !int_admits);

    ::fixy::check::pass(kTest, "  test_ctx_fits_topology_graph_runtime: PASSED\n");
}

static void test_topology_graph_pinned() {
    static_assert(!std::is_copy_constructible_v<topology::TopologyGraph>,
                  "a graph views the tables of its snapshot, so no copy outlives the call of with_graph");
    static_assert(!std::is_move_constructible_v<topology::TopologyGraph>,
                  "a graph views the tables of its snapshot, so no moved graph outlives the call of with_graph");
    static_assert(!std::is_copy_assignable_v<topology::TopologyGraph>);
    static_assert(!std::is_move_assignable_v<topology::TopologyGraph>);
    static_assert(std::is_trivially_destructible_v<topology::TopologyGraph>,
                  "The graph holds only views and owns no storage, so it must "
                  "destroy trivially.");
    ::fixy::check::pass(kTest, "  test_topology_graph_pinned:           PASSED\n");
}

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_topology_graph:\n");
    test_enum_names_come_from_reflection();
    test_link_layer_for_runtime();
    test_edge_id_runtime();
    test_default_topology_edge();
    test_snapshot_graph_round_trip();
    test_empty_topology_graph();
    test_ctx_fits_topology_graph_runtime();
    test_topology_graph_pinned();
    ::fixy::check::pass(kTest, "test_topology_graph: all PASSED\n");
    return 0;
}
