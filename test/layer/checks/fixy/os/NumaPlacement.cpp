// The compile-time checks of fixy/os/NumaPlacement.h.

#include <fixy/os/NumaPlacement.h>

namespace fixy::detail {

static_assert(numa_mask_bits % numa_mask_word_bits == 0);
static_assert(kMaxNumaNodes <= numa_mask_bits, "every node must have a bit in the mask that mbind reads");

}  // namespace fixy::detail

namespace fixy::detail::numa_placement_invariants {

using numa_placement_witness::ProbeRegion;
using Placement = NumaPlacement<ProbeRegion, mmap::prot::WriteCopy>;
using Region = Placement::region_type;

// The gate, from a scope that the mint does not befriend.  Each cell
// names a route that builds a proof with no call to mbind.  test/fixy/neg/
// holds the same routes as negative-compile fixtures.
static_assert(!std::is_default_constructible_v<Placement>,
              "the default constructor of NumaPlacement must not be public: it claims a binding nobody made.");
static_assert(!std::is_constructible_v<Placement, Region, NumaNodeId>,
              "the value constructor of NumaPlacement must not be public: it claims a binding nobody made.");
static_assert(!std::is_copy_constructible_v<Placement> && !std::is_copy_assignable_v<Placement>,
              "a placement proof owns its region, so a copy must be refused.");
static_assert(std::is_nothrow_move_constructible_v<Placement> && std::is_nothrow_move_assignable_v<Placement>);
static_assert(!std::is_trivially_copyable_v<Placement> && !std::is_implicit_lifetime_v<Placement>
                  && !std::is_aggregate_v<Placement>,
              "std::bit_cast and std::start_lifetime_as must not build a placement proof.");

// The share mode is part of the region type, so a shared or a file
// region has no path to the mint.
static_assert(std::is_same_v<Region::share_type, mmap::share::Anonymous>);

using IoBlockCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Test,
    ::foundation::effects::Row<::foundation::effects::Effect::Test, ::foundation::effects::Effect::IO,
                               ::foundation::effects::Effect::Block>>;
using IoOnlyCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Test,
    ::foundation::effects::Row<::foundation::effects::Effect::Test, ::foundation::effects::Effect::IO>>;
using ForegroundCtx = ::foundation::effects::Ctx<>;

static_assert(numa::CtxFitsNumaBind<IoBlockCtx>);
static_assert(!numa::CtxFitsNumaBind<IoOnlyCtx>,
              "a context without Block must not bind memory: mbind can park the caller while it moves pages.");
static_assert(!numa::CtxFitsNumaBind<ForegroundCtx>);

// The policy proof has the gate of the bind proof: no route builds one
// with no call to mbind.
using Interleaved = NumaPolicyPlacement<NumaPolicy::interleave, ProbeRegion, mmap::prot::WriteCopy>;
static_assert(!std::is_default_constructible_v<Interleaved> && !std::is_constructible_v<Interleaved, Region>,
              "a policy proof comes only from mint_numa_policy");
static_assert(!std::is_copy_constructible_v<Interleaved> && std::is_nothrow_move_constructible_v<Interleaved>);
static_assert(!std::is_trivially_copyable_v<Interleaved> && !std::is_aggregate_v<Interleaved>,
              "std::bit_cast and aggregate initialization must not build a policy proof");
static_assert(Interleaved::policy == NumaPolicy::interleave);

// The proof gives its nodes as a value, so no reference to its storage goes
// out.
static_assert(std::is_same_v<decltype(std::declval<Interleaved const&>().nodes()), NumaNodeSet>);

// The bind proof gives its node as a value, and no node after a move.  It
// admits a claim of its node or of no node, and no claim of each node: no
// sentinel reaches the door.
static_assert(std::is_same_v<decltype(std::declval<Placement const&>().node()), Option<NumaNodeId>>);
static_assert(!std::is_invocable_v<decltype(numa_node_set_of), NumaNodeClaim>,
              "a door that takes one node takes no claim of each node");

}  // namespace fixy::detail::numa_placement_invariants

namespace fixy::detail::numa_mask_invariants {

// The node mask is the set of the nodes of the base: 32 bytes, one bit for
// each node, and the set of one node holds that node alone.
static_assert(sizeof(NumaNodeSet) == 32);
static_assert(numa_node_set_of(NumaNodeId::constant<253>()).size() == 1
              && numa_node_set_of(NumaNodeId::constant<253>()).test(NumaNodeId::constant<253>()));

// The node list of the kernel.
[[nodiscard]] consteval NumaNodeSet nodes_of(TextView text) {
    return numa::parse_numa_node_list(text).expect("the list parses");
}
template <class... Ids>
[[nodiscard]] consteval NumaNodeSet nodes(Ids... ids) {
    NumaNodeSet mask{};
    (mask.set(::foundation::core::narrow<std::uint64_t>(ids)
                  .and_then([](std::uint64_t raw) { return NumaNodeId::check(raw); })
                  .expect("each id names a node")),
     ...);
    return mask;
}
static_assert(nodes_of("0") == nodes(0) && nodes_of("0-1") == nodes(0, 1));
static_assert(nodes_of("0-1,4\n") == nodes(0, 1, 4) && nodes_of("2,0-1") == nodes(0, 1, 2));
static_assert(nodes_of("253") == nodes(253));

// The thread policy: the words that the read names, and the policies that
// the set takes.
using ::fixy::numa::is_settable_thread_policy;
using ::fixy::numa::thread_policy_kind_of;
using ::fixy::numa::thread_policy_of;
using ::fixy::numa::ThreadMemoryPolicy;
using ::fixy::numa::ThreadPolicyKind;
static_assert(thread_policy_kind_of(0).is_some_and([](ThreadPolicyKind kind) {
    return kind == ThreadPolicyKind::first_touch;
}));
static_assert(thread_policy_kind_of(3).is_some_and([](ThreadPolicyKind kind) {
    return kind == ThreadPolicyKind::interleave;
}));
static_assert(thread_policy_kind_of(4).is_some_and([](ThreadPolicyKind kind) {
    return kind == ThreadPolicyKind::local;
}));
static_assert(thread_policy_kind_of(5).is_some_and([](ThreadPolicyKind kind) {
    return kind == ThreadPolicyKind::preferred_many;
}));
static_assert(thread_policy_kind_of(6).is_none(), "MPOL_WEIGHTED_INTERLEAVE is a policy that the door does not name.");
static_assert(thread_policy_kind_of(3 | (1 << 15)).is_none(), "a word with a mode flag is no plain policy.");
static_assert(thread_policy_of(ThreadPolicyKind::preferred, nodes()).kind == ThreadPolicyKind::local,
              "a kernel before 5.14 gives MPOL_LOCAL as MPOL_PREFERRED with no node.");
static_assert(thread_policy_of(ThreadPolicyKind::preferred, nodes(1)).kind == ThreadPolicyKind::preferred);
static_assert(thread_policy_of(ThreadPolicyKind::first_touch, nodes()) == ThreadMemoryPolicy{});
static_assert(is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::local}));
static_assert(!is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::local, .nodes = nodes(0)}));
static_assert(is_settable_thread_policy(ThreadMemoryPolicy{}));
static_assert(!is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::first_touch, .nodes = nodes(0)}));
static_assert(is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::interleave,
                                                           .nodes = nodes(0, 1)}));
static_assert(!is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::bind, .nodes = nodes()}));
static_assert(is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::preferred, .nodes = nodes(1)}));
static_assert(!is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::preferred,
                                                            .nodes = nodes(0, 1)}));
static_assert(is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::preferred_many,
                                                           .nodes = nodes(0, 1)}));
static_assert(!is_settable_thread_policy(ThreadMemoryPolicy{.kind = ThreadPolicyKind::preferred_many,
                                                            .nodes = nodes()}));
static_assert(!(ThreadMemoryPolicy{.kind = ThreadPolicyKind::bind, .nodes = nodes(0)}
                == ThreadMemoryPolicy{.kind = ThreadPolicyKind::interleave, .nodes = nodes(0)}));

// The policy of a range: the words that the read names, and a new range that
// follows its thread with no node.
using ::fixy::numa::range_policy_kind_of;
using ::fixy::numa::RangeMemoryPolicy;
using ::fixy::numa::RangePolicyKind;
static_assert(range_policy_kind_of(0).is_some_and([](RangePolicyKind kind) {
    return kind == RangePolicyKind::follows_thread;
}));
static_assert(range_policy_kind_of(1).is_some_and([](RangePolicyKind kind) {
    return kind == RangePolicyKind::preferred;
}));
static_assert(range_policy_kind_of(2).is_some_and([](RangePolicyKind kind) { return kind == RangePolicyKind::bind; }));
static_assert(range_policy_kind_of(3).is_some_and([](RangePolicyKind kind) {
    return kind == RangePolicyKind::interleave;
}));
static_assert(range_policy_kind_of(4).is_some_and([](RangePolicyKind kind) {
    return kind == RangePolicyKind::first_touch;
}));
static_assert(range_policy_kind_of(5).is_some_and([](RangePolicyKind kind) {
    return kind == RangePolicyKind::preferred_many;
}));
static_assert(range_policy_kind_of(1 | (1 << 15)) == range_policy_kind_of(1));
static_assert(range_policy_kind_of(5 | (1 << 15)) == range_policy_kind_of(5));
static_assert(range_policy_kind_of(6).is_none(), "MPOL_WEIGHTED_INTERLEAVE is a policy that the door does not name.");
static_assert(range_policy_kind_of(2 | (1 << 15)).is_none(), "a word with a mode flag is no plain policy.");
static_assert(RangeMemoryPolicy{} == RangeMemoryPolicy{.kind = RangePolicyKind::follows_thread, .nodes = nodes()});
static_assert(!(RangeMemoryPolicy{.kind = RangePolicyKind::bind, .nodes = nodes(0)}
                == RangeMemoryPolicy{.kind = RangePolicyKind::bind, .nodes = nodes(0, 1)}));
static_assert(numa::parse_numa_node_list("").is_none() && numa::parse_numa_node_list("254").is_none(),
              "an empty list and a node past 253 give no mask");
static_assert(numa::parse_numa_node_list("3-1").is_none() && numa::parse_numa_node_list("0,,1").is_none()
                  && numa::parse_numa_node_list("0-").is_none() && numa::parse_numa_node_list("x").is_none(),
              "a range that runs backward and a part that is no number give no mask");

// The line of the allowed nodes of a planted status.
static_assert(numa::allowed_numa_nodes_of_status("Name:\tcrucible\nMems_allowed:\t00000003\nMems_allowed_list:\t0-1\n"
                                                 "voluntary_ctxt_switches:\t1\n")
                  .expect("the status has the line")
              == nodes(0, 1));
static_assert(numa::allowed_numa_nodes_of_status("Name:\tcrucible\nMems_allowed:\t00000001\n").is_none(),
              "a status with no list of the allowed nodes gives no mask");

}  // namespace fixy::detail::numa_mask_invariants
