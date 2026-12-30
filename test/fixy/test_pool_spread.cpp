// Tests of the order that spreads a call over the dies of the host: the spread
// of fixy/concurrent/WorkerPlan.h and MemberOrder::spread of
// fixy/concurrent/WorkerPool.h.
//
// The planted host of most tests has one node of two dies, each die with two L3
// groups of two cores: the dies are the CPUs 0 to 3 and 4 to 7.  The pool does not
// pin its threads, so the CPUs of the planted host need not exist.
//
// The test of the pool holds each worker in a grain, posts the tickets of a
// call, and lets one worker go.  A worker that searches takes the ticket of its
// own mailbox first, so the first range that it runs tells which worker the map
// named, in each schedule.  Each wait has a failure bound with the name of the
// wait (test/bounded_wait.h).

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/CallShape.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/RangeCall.h>
#include <fixy/concurrent/SpreadOrder.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Topology.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>

#include "../bounded_wait.h"
#include "shape_tree.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::bounded_wait::wait_for;
using ::fixy::topology::HostTrust;
using ::fixy::topology::LevelConfidence;
using ::fixy::topology::LevelTrust;
using ::fixy::topology::MeasuredTrust;
using ::fixy::topology::SmtDeclaration;
using ::fixy::topology::Topology;
using ::fixy::topology::TopologyLevel;
using ::foundation::core::Atomic;
using ::foundation::core::GrainId;
using ::foundation::core::GrainPlan;
using shape_tree::PlantText;
using shape_tree::ShapeTree;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};
// The bare tag of Nondet of a read of the member that runs a worker.
constexpr eff::cap::Nondet kSnapshot = eff::testing::test().nondet;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

constexpr std::uint32_t kWorkers = 8;
using Host = cc::PoolHost<kWorkers, 1>;
using Worker = cc::PoolWorker<kWorkers, 1>;
using Plan = cc::WorkerPlan<kWorkers>;
using Named = ::fixy::FixedArray<std::uint32_t, kWorkers>;

// A host as a table: the nodes, the dies of a node, the L3 groups of a die and
// the cores of a group.  Each core has one CPU, and the CPUs count through the
// groups, the dies and the nodes.
struct HostShape {
    std::uint32_t nodes = 1;
    std::uint32_t dies = 2;
    std::uint32_t groups = 2;
    std::uint32_t cores = 2;

    [[nodiscard]] constexpr std::uint32_t cpus_of_die() const noexcept { return groups * cores; }
    [[nodiscard]] constexpr std::uint32_t cpus_of_node() const noexcept { return dies * cpus_of_die(); }
};

// Plants a host of a shape and probes it.
[[nodiscard]] Topology probe_shape(ShapeTree const& tree, HostShape shape) {
    auto const plant_run = [](std::uint32_t cpu, std::uint32_t length) {
        std::uint32_t const first = cpu / length * length;
        return ShapeTree::range(first, first + length - 1);
    };
    for (std::uint32_t cpu = 0; cpu < shape.nodes * shape.cpus_of_node(); ++cpu) {
        PlantText const alone = ShapeTree::number(cpu);
        PlantText const group = plant_run(cpu, shape.cores);
        PlantText const die = plant_run(cpu, shape.cpus_of_die());
        PlantText const die_id = ShapeTree::number(cpu % shape.cpus_of_node() / shape.cpus_of_die());
        tree.cpu(cpu, cpu / shape.cpus_of_node(), cpu % shape.cpus_of_node(), alone.view());
        tree.topology_file(cpu, "die_id", die_id.view());
        tree.topology_file(cpu, "die_cpus_list", die.view());
        tree.cache(cpu, 0, 1, "Data", "32K", alone.view());
        tree.cache(cpu, 1, 2, "Unified", "1024K", alone.view());
        tree.cache(cpu, 2, 3, "Unified", "16384K", group.view());
    }
    for (std::uint32_t node = 0; node < shape.nodes; ++node) {
        PlantText distance{};
        for (std::uint32_t other = 0; other < shape.nodes; ++other) {
            if (other != 0) distance.append(::fixy::TextView{" "}).expect("a distance row fits 128 characters");
            PlantText const value = ShapeTree::number(other == node ? 10 : 32);
            distance.append(value.view()).expect("a distance row fits 128 characters");
        }
        PlantText const cpus = plant_run(node * shape.cpus_of_node(), shape.cpus_of_node());
        tree.node(node, cpus.view(), distance.view());
    }
    return shape_tree::probe(tree);
}

// The trust of a host whose calibration saw each level of the list fail on each
// CPU.
template <class... Levels>
[[nodiscard]] HostTrust trust_without(Levels... failed) {
    LevelTrust levels = LevelTrust::of_declaration(SmtDeclaration::trusted);
    ((levels = levels.with(failed, LevelConfidence::contradicted)), ...);
    return HostTrust::of_measure(MeasuredTrust{.levels = levels, .covered = shape_tree::mask("0-7")},
                                 SmtDeclaration::trusted);
}

[[nodiscard]] cc::HostPlan<kWorkers> plan_of(Topology const& topology, HostTrust const& trust) {
    return cc::build_host_plan<kWorkers>(eff::testing::test().alloc, topology, trust,
                                         cc::PoolCpus::in_mask(shape_tree::mask("0-7")), cc::WorkerCount{kWorkers},
                                         cc::CallerPlace::none)
        .expect("the planted host has eight cores");
}

// The workers that a spread call from start names, in the order of its steps.
[[nodiscard]] Named spread_of(Plan const& plan, std::uint32_t start) {
    CRUCIBLE_FATAL_INVARIANT(plan.spread().size() == kWorkers);
    Named named{};
    for (std::uint32_t step = 0; step < kWorkers; ++step) {
        named.set(::fixy::Index<kWorkers>::check(step).expect("eight workers"),
                  cc::pick_spread_member(plan.spread(), cc::RosterWorker{start}, step).raw());
    }
    return named;
}

// The units are the dies when the trust holds that level, else the L3 groups,
// and with neither the plan has no seat.  A flat plan has none either.
void test_the_trust_picks_the_units() {
    ShapeTree const tree{};
    Topology const topology = probe_shape(tree, HostShape{});
    auto const dies = plan_of(topology, HostTrust::of_declaration(SmtDeclaration::trusted));
    auto const groups = plan_of(topology, trust_without(TopologyLevel::die));
    auto const neither = plan_of(topology, trust_without(TopologyLevel::die, TopologyLevel::l3_group));
    CRUCIBLE_FATAL_INVARIANT(spread_of(dies.workers, 0) == (Named{4U, 2U, 6U, 1U, 5U, 3U, 7U, 0U}));
    CRUCIBLE_FATAL_INVARIANT(spread_of(dies.workers, 5) == (Named{3U, 7U, 0U, 4U, 2U, 6U, 1U, 5U}));
    CRUCIBLE_FATAL_INVARIANT(spread_of(groups.workers, 0) == (Named{2U, 4U, 6U, 1U, 3U, 5U, 7U, 0U}));
    Plan const flat = Plan::flat(cc::WorkerCount{kWorkers});
    CRUCIBLE_FATAL_INVARIANT(neither.workers.spread().size() == 0 && flat.spread().size() == 0);
    ::fixy::check::pass(kTestRunner, "  the trust picks the dies, else the L3 groups, else no order\n");
}

constexpr std::uint32_t kMostCores = 32;
using ShapePlan = cc::HostPlan<kMostCores>;
using DieCounts = ::fixy::FixedArray<std::uint32_t, kMostCores>;

// The plan of one worker for each allowed CPU of a shape.
[[nodiscard]] ShapePlan plan_of_shape(HostShape shape, ::fixy::TextView allowed) {
    ShapeTree const tree{};
    auto const cpus = shape_tree::mask(allowed);
    cc::WorkerCount const count{::fixy::narrow<std::uint32_t>(cpus.popcount()).expect("at most 32 cores")};
    return cc::build_host_plan<kMostCores>(eff::testing::test().alloc, probe_shape(tree, shape),
                                           HostTrust::of_declaration(SmtDeclaration::trusted),
                                           cc::PoolCpus::in_mask(cpus), count, cc::CallerPlace::none)
        .expect("the planted host has a core for each worker");
}

[[nodiscard]] std::uint32_t cpu_of(ShapePlan const& plan, std::uint32_t worker) {
    return plan.cpu_of(cc::RosterWorker{worker}).expect("a worker of the plan has a CPU").raw();
}

// From each start worker a call names each worker one time and the start worker
// last, and it leaves no worker of the node of the start for a later step.  On a
// host with one count of cores for each die, the start and the first members of a
// call are as many on each die of the node, with a difference of at most one.
void check_each_start(HostShape shape, ::fixy::TextView allowed, bool is_even) {
    ShapePlan const plan = plan_of_shape(shape, allowed);
    ::fixy::View<cc::SpreadSeat const> const spread = plan.workers.spread();
    std::uint32_t const workers = ::fixy::narrow<std::uint32_t>(plan.count()).expect("at most 32 workers");
    CRUCIBLE_FATAL_INVARIANT(spread.size() == workers);
    for (std::uint32_t start = 0; start < workers; ++start) {
        std::uint32_t const node = cpu_of(plan, start) / shape.cpus_of_node();
        ::fixy::BitSet<kMostCores> seen{};
        DieCounts on_die{};
        bool has_left_node = false;
        auto const count_worker = [&](std::uint32_t worker) {
            std::uint32_t const cpu = cpu_of(plan, worker);
            seen.set(::fixy::Index<kMostCores>::check(worker).expect("a worker of the plan"));
            if (cpu / shape.cpus_of_node() != node) return;
            ::fixy::Index<kMostCores> const die =
                ::fixy::Index<kMostCores>::check(cpu % shape.cpus_of_node() / shape.cpus_of_die()).expect("a die");
            on_die.set(die, on_die.at(die) + 1);
        };
        count_worker(start);
        for (std::uint32_t step = 0; step + 1 < workers; ++step) {
            std::uint32_t const member = cc::pick_spread_member(spread, cc::RosterWorker{start}, step).raw();
            CRUCIBLE_FATAL_INVARIANT(!seen.test(::fixy::Index<kMostCores>::check(member).expect("a worker")));
            count_worker(member);
            bool const is_near = cpu_of(plan, member) / shape.cpus_of_node() == node;
            CRUCIBLE_FATAL_INVARIANT(!(is_near && has_left_node));
            has_left_node = !is_near;
            std::uint32_t least = kMostCores;
            std::uint32_t most = 0;
            for (std::uint32_t die = 0; die < shape.dies; ++die) {
                std::uint32_t const count = on_die.at(::fixy::Index<kMostCores>::check(die).expect("a die"));
                least = ::fixy::min(least, count);
                most = ::fixy::max(most, count);
            }
            CRUCIBLE_FATAL_INVARIANT(!is_even || most - least <= 1);
        }
        CRUCIBLE_FATAL_INVARIANT(cc::pick_spread_member(spread, cc::RosterWorker{start}, workers - 1).raw() == start);
    }
}

void test_each_start_names_each_worker_once() {
    check_each_start(HostShape{}, "0-7", true);
    check_each_start(HostShape{.nodes = 2}, "0-15", true);
    check_each_start(HostShape{.nodes = 1, .dies = 4, .groups = 2, .cores = 4}, "0-31", true);
    check_each_start(HostShape{.nodes = 3, .dies = 1, .groups = 3, .cores = 3}, "0-26", true);
    // Dies with other counts of cores, and nodes with other counts of dies.
    check_each_start(HostShape{.nodes = 2}, "3-15", false);
    check_each_start(HostShape{.nodes = 1, .dies = 4, .groups = 2, .cores = 4}, "4-23", false);
    check_each_start(HostShape{.nodes = 2}, "0-9", false);
    ::fixy::check::pass(kTestRunner, "  a call from each start names each worker one time, on even dies by turns\n");
}

// The die 0 has one core and the die 1 has four.  The first round takes both dies,
// and the later rounds take the die that has a worker left.
void test_a_round_skips_a_die_with_no_worker_left() {
    ShapePlan const plan = plan_of_shape(HostShape{}, "3-7");
    ::fixy::FixedArray<std::uint32_t, 5> cpus{};
    for (std::uint32_t step = 0; step < 5; ++step) {
        std::uint32_t const member = cc::pick_spread_member(plan.workers.spread(), cc::RosterWorker{0}, step).raw();
        cpus.set(::fixy::Index<5>::check(step).expect("five workers"), cpu_of(plan, member));
    }
    CRUCIBLE_FATAL_INVARIANT(cpus == (::fixy::FixedArray<std::uint32_t, 5>{4U, 6U, 5U, 7U, 3U}));
    ::fixy::check::pass(kTestRunner, "  a round skips a die with no worker left\n");
}

template <class HostedPlan>
[[nodiscard]] ::fixy::Box<Host> mint_host(HostedPlan const& plan) noexcept {
    return cc::mint_pool_host<kWorkers, 1>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, plan)
        .expect("the test starts each seat of the host");
}

// The first range that one worker runs in a call of three ranges of an order,
// while each other worker of the host is held.  The call has three grains, so
// the first grain of range r is r.
[[nodiscard]] std::uint32_t first_range_of(Host const& host, cc::MemberOrder order, std::uint32_t free_worker) {
    ::fixy::FixedArray<Atomic<bool>, kWorkers> is_released{};
    Atomic<std::uint32_t> holds{0};
    Atomic<std::uint32_t> first_range{0};
    auto const release = [&is_released](std::uint32_t worker) noexcept {
        is_released.with_element(::fixy::Index<kWorkers>::check(worker).expect("a worker of the host"),
                                 [](Atomic<bool>& own) noexcept { own.store_release(true); });
    };
    auto const range = [&release, &first_range, free_worker](Worker& /*worker*/, cc::GrainSpan span) noexcept {
        if (span.first().raw() != 0) {
            std::uint32_t const taken =
                ::fixy::narrow<std::uint32_t>(span.first().raw()).expect("a call of three grains");
            static_cast<void>(first_range.cas_acq_rel(0U, taken));
            return;
        }
        release(free_worker);
        wait_for("the first range of the free worker",
                 [&first_range]() noexcept { return first_range.load_acquire() != 0; });
    };
    auto const hold = [&holds, &is_released, &release, &range, order](Worker& worker, GrainId at) noexcept {
        if (at.raw() != 0) {
            static_cast<void>(holds.fetch_add_acq_rel(1));
            Atomic<bool> const& own = is_released.at(
                ::fixy::Index<kWorkers>::check(worker.index(kSnapshot)).expect("a held member is a worker"));
            wait_for("the release of a held worker", [&own]() noexcept { return own.load_acquire(); });
            return;
        }
        wait_for("the hold of each worker", [&holds]() noexcept { return holds.load_acquire() == kWorkers; });
        cc::TaskScope scope{};
        cc::CallShape const shape{.most_ranges = cc::RangeCount{3}, .order = order};
        bool const has_run =
            worker
                .for_each_waiting_span(kTestRunner, "range 0 waits for the first range of the free worker", scope,
                                       GrainPlan<1>{::fixy::ElementCount{3}}, shape, range)
                .is_ok();
        CRUCIBLE_FATAL_INVARIANT(has_run);
        for (std::uint32_t other = 0; other < kWorkers; ++other)
            release(other);
    };
    bool const has_ended = host.run(RunCtx{eff::testing::bg()}, [&hold](Worker& caller) noexcept {
        cc::TaskScope scope{};
        return caller
            .for_each_waiting_grain(kTestRunner, "each grain holds its worker until grain 0 releases it", scope,
                                    GrainPlan<1>{::fixy::ElementCount{kWorkers + 1}}, hold)
            .is_ok();
    });
    CRUCIBLE_FATAL_INVARIANT(has_ended);
    return first_range.load_acquire();
}

// A near call names the workers 0 and 1 for its ranges 1 and 2.  In a spread call
// the caller counts as the member at the place of worker 0, so the call names
// worker 4 on the other die and then worker 2 in the other L3 group.  Thus in a
// spread call the free worker 4 finds range 1 in its own mailbox, and the free
// worker 2 finds range 2.  In a near call the mailbox of worker 2 is empty, and
// it takes range 1 from the mailbox of worker 0, which its search meets first.
void test_a_spread_call_names_a_worker_of_each_die() {
    constexpr std::uint32_t kRounds = 16;
    ShapeTree const tree{};
    ::fixy::Box<Host> const host =
        mint_host(plan_of(probe_shape(tree, HostShape{}), HostTrust::of_declaration(SmtDeclaration::trusted)));
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        CRUCIBLE_FATAL_INVARIANT(first_range_of(*host, cc::MemberOrder::spread, 2) == 2);
        CRUCIBLE_FATAL_INVARIANT(first_range_of(*host, cc::MemberOrder::spread, 4) == 1);
        CRUCIBLE_FATAL_INVARIANT(first_range_of(*host, cc::MemberOrder::near, 1) == 2);
        CRUCIBLE_FATAL_INVARIANT(first_range_of(*host, cc::MemberOrder::near, 2) == 1);
    }
    ::fixy::check::pass(kTestRunner, "  a spread call names a worker of each die, and a near call does not\n");
}

// A pool with no known order takes the near map for a spread call.
void test_a_flat_pool_takes_the_near_map() {
    ::fixy::Box<Host> const host = mint_host(Plan::flat(cc::WorkerCount{kWorkers}));
    CRUCIBLE_FATAL_INVARIANT(first_range_of(*host, cc::MemberOrder::spread, 1) == 2);
    ::fixy::check::pass(kTestRunner, "  a pool with no known die takes the near map for a spread call\n");
}

// Each order runs each grain one time.
void test_each_order_runs_each_grain_once() {
    constexpr std::size_t kGrains = 1000;
    ShapeTree const tree{};
    ::fixy::Box<Host> const host =
        mint_host(plan_of(probe_shape(tree, HostShape{}), HostTrust::of_declaration(SmtDeclaration::trusted)));
    for (cc::MemberOrder const order :
         ::fixy::FixedArray<cc::MemberOrder, 2>{cc::MemberOrder::near, cc::MemberOrder::spread}) {
        ::fixy::FixedArray<Atomic<std::uint32_t>, kGrains> runs{};
        auto const count = [&runs](Worker& /*worker*/, cc::GrainSpan span) noexcept {
            for (std::size_t grain = span.first().raw(); grain < span.end().raw(); ++grain) {
                runs.with_element(
                    ::fixy::Index<kGrains>::check(grain).expect("a grain of the plan"),
                    [](Atomic<std::uint32_t>& run) noexcept { static_cast<void>(run.fetch_add_acq_rel(1)); });
            }
        };
        bool const has_ended = host->run(RunCtx{eff::testing::bg()}, [&count, order](Worker& caller) noexcept {
            cc::TaskScope scope{};
            cc::CallShape const shape{.most_ranges = cc::RangeCount{kWorkers + 1}, .order = order};
            return caller
                .for_each_waiting_span(kTestRunner, "a count of each grain finds a grain that two spans hold", scope,
                                       GrainPlan<1>{::fixy::ElementCount{kGrains}}, shape, count)
                .is_ok();
        });
        CRUCIBLE_FATAL_INVARIANT(has_ended);
        for (Atomic<std::uint32_t> const& grain : runs)
            CRUCIBLE_FATAL_INVARIANT(grain.load_acquire() == 1);
    }
    ::fixy::check::pass(kTestRunner, "  a near and a spread call run each of {} grains one time\n", kGrains);
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_pool_spread:\n");
    test_the_trust_picks_the_units();
    test_each_start_names_each_worker_once();
    test_a_round_skips_a_die_with_no_worker_left();
    test_a_spread_call_names_a_worker_of_each_die();
    test_a_flat_pool_takes_the_near_map();
    test_each_order_runs_each_grain_once();
    ::fixy::check::pass(kTestRunner, "test_pool_spread: ALL PASSED\n");
    return 0;
}
