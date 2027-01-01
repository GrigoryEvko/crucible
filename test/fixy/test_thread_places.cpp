// The places of the threads that talk, on planted hosts
// (place_talking_threads of fixy/concurrent/ThreadPlaces.h).
//
// The planted host has two NUMA nodes with two L3 groups each.  A group holds four
// cores of two CPUs: the cores 0 to 3 with the CPUs 0-3,16-19, and so on up to the
// cores 12 to 15.  Each case starts from a table of claims of its own.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/concurrent/ThreadPlaces.h>
#include <fixy/os/CpuList.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>

#include <foundation/algebra/lattices/AffinityLattice.h>

#include "shape_tree.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::CpuIndex;
using ::fixy::thread::TalkGroup;
using ::fixy::thread::ThreadPlace;
using ::fixy::topology::HostTrust;
using ::fixy::topology::LevelConfidence;
using ::fixy::topology::LevelTrust;
using ::fixy::topology::MeasuredTrust;
using ::fixy::topology::SmtDeclaration;
using ::fixy::topology::Topology;
using ::fixy::topology::TopologyLevel;
using shape_tree::kTest;
using shape_tree::mask;
using shape_tree::PlantText;
using shape_tree::ShapeTree;

constexpr HostTrust kDeclared = HostTrust::of_declaration(SmtDeclaration::trusted);

// Plants the host with an L3 cache for each cores_of_group cores.
void plant_host(ShapeTree const& tree, std::uint32_t cores_of_group) {
    for (std::uint32_t core = 0; core < 16; ++core) {
        std::uint32_t const first = core - core % cores_of_group;
        PlantText group = ShapeTree::range(first, first + cores_of_group - 1);
        group.append(::fixy::TextView{","}).expect("a planted text fits 128 characters");
        PlantText const siblings = ShapeTree::range(first + 16, first + 16 + cores_of_group - 1);
        group.append(siblings.view()).expect("a planted text fits 128 characters");
        PlantText const pair = ShapeTree::pair(core, core + 16);
        for (std::uint32_t const cpu : ::fixy::FixedArray<std::uint32_t, 2>{core, core + 16}) {
            tree.cpu(cpu, 0, core, pair.view());
            tree.cache(cpu, 0, 3, "Unified", "32768K", group.view());
        }
    }
    tree.node(0, "0-7,16-23", "10 20");
    tree.node(1, "8-15,24-31", "20 10");
}

[[nodiscard]] Topology probe_host(ShapeTree const& tree) {
    plant_host(tree, 4);
    return shape_tree::probe(tree);
}

[[nodiscard]] cc::StarterPlace starter_on(std::uint32_t cpu, ::fixy::TextView allowed) {
    return cc::StarterPlace{.allowed = mask(allowed), .cpu = CpuIndex{cpu}};
}

// The places of the threads of one call, and the cores that they claimed.
template <std::size_t Count>
struct Placed {
    ::fixy::FixedArray<ThreadPlace, Count> threads;
    AffinityMask claimed;
};

// Places Count threads, calls while_held, and gives the cores back.  group_of gives the
// group of each thread.
template <std::size_t Count, class GroupOf, class WhileHeld>
[[nodiscard]] Placed<Count> place_groups(cc::CpuClaims& claims, Topology const& host, HostTrust const& trust,
                                         cc::StarterPlace const& starter, GroupOf group_of,
                                         WhileHeld while_held) noexcept {
    auto [claimed, threads] = ::fixy::build_fixed_array<ThreadPlace, Count>(
        [&claims, &host, &trust, &starter, &group_of, &while_held](auto run) noexcept -> AffinityMask {
            std::size_t thread = 0;
            for (ThreadPlace& place : run) {
                place.group = group_of(::fixy::Index<Count>::check(thread).expect("a place for each thread"));
                ++thread;
            }
            cc::CpuSetClaim const claim = cc::place_talking_threads(claims, host, trust, starter, std::move(run));
            while_held();
            return claim.cpus();
        });
    return Placed<Count>{threads, claimed};
}

// Places Count threads that are one group, and calls while_held before the end of the
// claim.
template <std::size_t Count, class WhileHeld>
[[nodiscard]] Placed<Count> place_one_group(cc::CpuClaims& claims, Topology const& host, HostTrust const& trust,
                                            cc::StarterPlace const& starter, WhileHeld while_held) noexcept {
    return place_groups<Count>(
        claims, host, trust, starter, [](::fixy::Index<Count>) noexcept { return TalkGroup{0}; }, while_held);
}

template <std::size_t Count>
[[nodiscard]] Placed<Count> place_one_group(cc::CpuClaims& claims, Topology const& host, HostTrust const& trust,
                                            cc::StarterPlace const& starter) noexcept {
    return place_one_group<Count>(claims, host, trust, starter, []() noexcept {});
}

// True when each of the places has the mask and a core of it.
[[nodiscard]] bool have_mask(::fixy::View<ThreadPlace const> places, AffinityMask const& cpus) {
    for (ThreadPlace const& place : places) {
        if (!(place.cpus == cpus)) return false;
        for (CpuIndex const core : place.core) {
            if (!cpus.holds(core)) return false;
        }
        if (place.core.is_none()) return false;
    }
    return true;
}

[[nodiscard]] bool have_no_place(::fixy::View<ThreadPlace const> places) {
    for (ThreadPlace const& place : places) {
        if (!place.cpus.is_empty() || place.core.is_some()) return false;
    }
    return true;
}

// A group that fits goes to the L3 group of its starter, with a core for each thread,
// and it keeps the CPUs of the starter for the threads that it starts.
void test_group_goes_to_the_starter() {
    ShapeTree const tree{};
    Topology const host = probe_host(tree);
    for (std::uint32_t const cpu : ::fixy::FixedArray<std::uint32_t, 3>{0, 21, 14}) {
        cc::CpuClaims claims{};
        auto const placed = place_one_group<4>(claims, host, kDeclared, starter_on(cpu, "0-31"));
        AffinityMask const group =
            ::fixy::topology::l3_group_of(host, CpuIndex{cpu}).expect("each CPU of the host is in a group");
        CRUCIBLE_TEST_ASSERT(kTest, have_mask(placed.threads.view(), group));
        CRUCIBLE_TEST_ASSERT(kTest, placed.claimed.popcount() == 4);
        for (ThreadPlace const& place : placed.threads) {
            CRUCIBLE_TEST_ASSERT(kTest, place.allowed == mask("0-31"));
        }
    }
    ::fixy::check::pass(kTest, "  a group of threads goes to the L3 group of its starter\n");
}

// A second group does not go to the taken cores.  It takes the other L3 group of the
// node, and the next one goes to the other node.  The end of a claim gives the cores
// back.
void test_groups_of_two_calls_stay_apart() {
    ShapeTree const tree{};
    Topology const host = probe_host(tree);
    cc::CpuClaims claims{};
    cc::StarterPlace const starter = starter_on(5, "0-31");
    auto const beside_two_calls = [&claims, &host, &starter]() noexcept {
        auto const third = place_one_group<4>(claims, host, kDeclared, starter, [&claims]() noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, claims.claimed().popcount() == 9);
        });
        CRUCIBLE_TEST_ASSERT(kTest, have_mask(third.threads.view(), mask("8-11,24-27")));
    };
    auto const beside_one_call = [&claims, &host, &starter, &beside_two_calls]() noexcept {
        auto const second = place_one_group<2>(claims, host, kDeclared, starter, beside_two_calls);
        CRUCIBLE_TEST_ASSERT(kTest, have_mask(second.threads.view(), mask("0-3,16-19")));
    };
    auto const first = place_one_group<3>(claims, host, kDeclared, starter, beside_one_call);
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(first.threads.view(), mask("4-7,20-23")));
    CRUCIBLE_TEST_ASSERT(kTest, claims.claimed().is_empty());
    ::fixy::check::pass(kTest, "  the groups of three calls take three L3 groups, the near ones first\n");
}

// A group larger than an L3 group goes to as few of them as possible, in the order of
// its bodies.
void test_large_group_is_cut_in_order() {
    ShapeTree const tree{};
    Topology const host = probe_host(tree);
    cc::CpuClaims claims{};
    ::fixy::FixedArray<CpuIndex, 1> const taken{CpuIndex{2}};
    cc::CpuSetClaim const other = claims.claim_each(taken.view(), 1);
    auto const placed = place_one_group<6>(claims, host, kDeclared, starter_on(0, "0-31"));
    // The group of the starter has three free cores.  The nearest one with four takes the
    // first four threads, and the group of the starter takes the rest.
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(placed.threads.view().prefix<4>(), mask("4-7,20-23")));
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(placed.threads.view().suffix<2>(), mask("0-3,16-19")));
    ::fixy::check::pass(kTest, "  a group larger than an L3 group stays together in the order of its bodies\n");
}

// Two groups of one call go to two L3 groups when one has no room for both, and a body
// that talks to no other one gets no place.
void test_each_group_of_a_call_stays_together() {
    ShapeTree const tree{};
    Topology const host = probe_host(tree);
    cc::CpuClaims claims{};
    ::fixy::FixedArray<TalkGroup, 6> const groups{TalkGroup{0}, TalkGroup{1}, TalkGroup{0},
                                                  TalkGroup{3}, TalkGroup{1}, TalkGroup{1}};
    auto const placed = place_groups<6>(
        claims, host, kDeclared, starter_on(0, "0-31"),
        [&groups](::fixy::Index<6> thread) noexcept { return groups.at(thread); }, []() noexcept {});
    auto const threads = placed.threads.view();
    CRUCIBLE_TEST_ASSERT(kTest, placed.claimed.popcount() == 5);
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(threads.window_at<0, 1>(), mask("0-3,16-19")));
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(threads.window_at<2, 1>(), mask("0-3,16-19")));
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(threads.window_at<1, 1>(), mask("4-7,20-23")));
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(threads.window_at<4, 2>(), mask("4-7,20-23")));
    CRUCIBLE_TEST_ASSERT(kTest, have_no_place(threads.window_at<3, 1>()));
    ::fixy::check::pass(kTest, "  each group of a call stays together, and a lone body gets no place\n");
}

// The mask holds only CPUs of the starter.  A group with more threads than free cores
// gets no place and claims nothing.
void test_starter_mask_bounds_the_places() {
    ShapeTree const tree{};
    Topology const host = probe_host(tree);
    cc::CpuClaims claims{};
    cc::StarterPlace const starter = starter_on(1, "1-2,5-7");
    auto const pair = place_one_group<2>(claims, host, kDeclared, starter, [&claims, &host, &starter]() noexcept {
        auto const crowd = place_one_group<4>(claims, host, kDeclared, starter);
        CRUCIBLE_TEST_ASSERT(kTest, have_no_place(crowd.threads.view()));
        CRUCIBLE_TEST_ASSERT(kTest, crowd.claimed.is_empty());
    });
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(pair.threads.view(), mask("1-2")));
    // The two CPUs of one core are one core.
    auto const siblings = place_one_group<2>(claims, host, kDeclared, starter_on(3, "3,19"));
    CRUCIBLE_TEST_ASSERT(kTest, have_no_place(siblings.threads.view()));
    CRUCIBLE_TEST_ASSERT(kTest, siblings.claimed.is_empty());
    ::fixy::check::pass(kTest, "  the places stay in the mask of the starter, with a core for each thread\n");
}

// An L3 group that the trust does not hold, a host with no L3 cache, and groups of one
// core give no place.
void test_no_group_gives_no_place() {
    ShapeTree const tree{};
    Topology const host = probe_host(tree);
    cc::CpuClaims claims{};
    LevelTrust const no_groups = LevelTrust::of_declaration(SmtDeclaration::trusted)
                                     .with(TopologyLevel::l3_group, LevelConfidence::contradicted);
    HostTrust const contradicted =
        HostTrust::of_measure(MeasuredTrust{.levels = no_groups, .covered = mask("0-31")}, SmtDeclaration::trusted);
    auto const untrusted = place_one_group<2>(claims, host, contradicted, starter_on(0, "0-31"));
    CRUCIBLE_TEST_ASSERT(kTest, untrusted.claimed.is_empty() && have_no_place(untrusted.threads.view()));

    ShapeTree const lone_tree{};
    plant_host(lone_tree, 1);
    Topology const lone_cores = shape_tree::probe(lone_tree);
    auto const lone = place_one_group<2>(claims, lone_cores, kDeclared, starter_on(0, "0-31"));
    CRUCIBLE_TEST_ASSERT(kTest, lone.claimed.is_empty() && have_no_place(lone.threads.view()));
    ::fixy::check::pass(kTest, "  a host with no trusted L3 group gives no place\n");
}

// The threads leave isolated CPUs alone while the starter has others.  A starter with
// only isolated CPUs gives each thread one CPU.
void test_isolated_cpus_take_one_thread_each() {
    ShapeTree const tree{};
    tree.write("devices/system/cpu/isolated", "0-1,16-17");
    Topology const host = probe_host(tree);
    cc::CpuClaims claims{};
    auto const beside = place_one_group<2>(claims, host, kDeclared, starter_on(2, "0-31"));
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(beside.threads.view(), mask("2-3,18-19")));
    auto const inside = place_one_group<2>(claims, host, kDeclared, starter_on(0, "0-1,16-17"));
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(inside.threads.view().prefix<1>(), mask("0")));
    CRUCIBLE_TEST_ASSERT(kTest, have_mask(inside.threads.view().suffix<1>(), mask("1")));
    ::fixy::check::pass(kTest, "  only a starter with isolated CPUs alone gives each thread one CPU\n");
}

// The question of a thread about the L3 group of a CPU, on the host of the run.  Before the load of the
// host facts, the answer is false.  After it, the thread shares its own group in each case, and it
// does not share the group of some CPU when the trust holds two groups.  The thread can move between
// two questions, so the test counts the answers and names no CPU.
void test_the_l3_group_of_a_partner() {
    using ::fixy::concurrent::ParallelismRule;
    CRUCIBLE_TEST_ASSERT(kTest, !cc::is_in_other_l3_group(CpuIndex{0}));
    ParallelismRule::load_host_facts(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    CRUCIBLE_TEST_ASSERT(kTest, !cc::is_in_other_l3_group(CpuIndex{~std::uint32_t{0}}));
    ParallelismRule::with_host_topology(
        [](Topology const& host) noexcept {
            bool has_two_groups = false;
            std::size_t cpus = 0;
            std::size_t others = 0;
            CpuIndex const first = host.online_cpus().first().expect("a host has a CPU");
            for (CpuIndex const cpu : host.online_cpus()) {
                has_two_groups |=
                    ::fixy::topology::are_in_two_l3_groups(host, ParallelismRule::host_trust(), first, cpu);
                ++cpus;
                if (cc::is_in_other_l3_group(cpu)) ++others;
            }
            CRUCIBLE_TEST_ASSERT(kTest, others < cpus);
            CRUCIBLE_TEST_ASSERT(kTest, (others != 0) == has_two_groups);
        },
        []() noexcept { CRUCIBLE_TEST_ASSERT(kTest, false && "the load above keeps the topology"); });
    ::fixy::check::pass(kTest, "  a thread shares the L3 group of some CPUs and not of the others\n");
}

}  // namespace

int main() {
    test_the_l3_group_of_a_partner();
    test_group_goes_to_the_starter();
    test_groups_of_two_calls_stay_apart();
    test_large_group_is_cut_in_order();
    test_each_group_of_a_call_stays_together();
    test_starter_mask_bounds_the_places();
    test_no_group_gives_no_place();
    test_isolated_cpus_take_one_thread_each();
    ::fixy::check::pass(kTest, "test_thread_places passed\n");
    return 0;
}
