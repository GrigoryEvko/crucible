// Every assertion here is structural rather than numerical.  The chosen
// factor depends on the cache sizes and core count of the host, so the
// tests state invariants that hold on any supported machine instead of
// pinning the values one machine happens to produce.
//
// The boundary cells follow the boundary rule of
// fixy/concurrent/ParallelismRule.h: a set of exactly one cache's size
// is inside that cache.  A failed check records the failure
// and returns from its case, because nothing in this tree throws.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Topology.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>

using namespace fixy::concurrent;
using ::fixy::topology::Topology;

#define CRUCIBLE_TEST_REQUIRE(...)                                                        \
    do {                                                                                  \
        if (!(__VA_ARGS__)) [[unlikely]] {                                                \
            std::fprintf(stderr, "FAIL: %s (%s:%d)\n", #__VA_ARGS__, __FILE__, __LINE__); \
            ++total_failed;                                                               \
            return;                                                                       \
        }                                                                                 \
    } while (0)

namespace {

int total_failed = 0;

// The bare tag of Nondet of each read of the facts of the host.
constexpr ::foundation::effects::cap::Nondet kFactsRead = ::foundation::effects::testing::test().nondet;

// The topology of this host that the host facts of the process keep.  The
// first call loads the facts, and each other call reads the cell.
[[nodiscard]] Topology const& loaded_topology() noexcept {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    return *ParallelismRule::load_host_topology(startup);
}

// Before the load, the rule reads the fallback facts: one CPU, so each
// decision is sequential, and the clusters of the cell are empty.  The case
// runs first, before each other case loads the facts.
void test_fallback_before_the_load() {
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::are_host_facts_loaded(kFactsRead));
    HostFacts const facts = ParallelismRule::host_facts(kFactsRead);
    CRUCIBLE_TEST_REQUIRE(facts.process_cpus == 1);
    CRUCIBLE_TEST_REQUIRE(facts.l1d_bytes == Topology::kFallbackL1d);
    CRUCIBLE_TEST_REQUIRE(facts.l3_bytes == Topology::kFallbackL3);
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::with_host_topology([](Topology const&) noexcept { return true; },
                                                               []() noexcept { return false; }));
    WorkBudget const huge{.read_bytes = Topology::kFallbackL3 * 100, .write_bytes = 0, .item_count = 1};
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::recommend(kFactsRead, huge).is_parallel());
    // The load ends the fallback, and a second load gives the same facts.
    HostFacts const loaded =
        ParallelismRule::load_host_facts(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::are_host_facts_loaded(kFactsRead));
    HostFacts const again = ParallelismRule::host_facts(kFactsRead);
    CRUCIBLE_TEST_REQUIRE(again.process_cpus == loaded.process_cpus && again.l3_bytes == loaded.l3_bytes
                          && again.l2_bytes == loaded.l2_bytes && again.l1d_bytes == loaded.l1d_bytes);
    // The kept facts are the facts of the kept topology and of the trust of the
    // kept profile, which the load computes one time.
    Topology const& topology = loaded_topology();
    CRUCIBLE_TEST_REQUIRE(again.numa_nodes == topology.numa_nodes()
                          && again.process_cpus == topology.process_cpu_count()
                          && again.l3_bytes == topology.l3_instance_bytes());
    CRUCIBLE_TEST_REQUIRE(again.largest_l3_group_cores
                          == ::fixy::topology::largest_l3_group_cores(topology, ParallelismRule::host_trust()));
    CRUCIBLE_TEST_REQUIRE(again.largest_l3_group_cores >= 1
                          && again.largest_l3_group_cores <= topology.largest_l3_group_cpus());
}

[[nodiscard]] constexpr bool on_factor_ladder_(std::size_t factor) noexcept {
    return factor == 1 || factor == 2 || factor == 4 || factor == 8 || factor == 16;
}

void test_classify_boundaries() {
    const auto& topo = loaded_topology();
    const std::size_t l1d = topo.l1d_per_core_bytes();
    const std::size_t l2 = topo.l2_per_core_bytes();
    const std::size_t l3 = topo.l3_instance_bytes();

    CRUCIBLE_TEST_REQUIRE(ParallelismRule::classify(kFactsRead, 0) == Tier::L1Resident);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::classify(kFactsRead, l1d) == Tier::L1Resident);

    CRUCIBLE_TEST_REQUIRE(ParallelismRule::classify(kFactsRead, l1d + 1) == Tier::L2Resident);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::classify(kFactsRead, l2) == Tier::L2Resident);

    CRUCIBLE_TEST_REQUIRE(ParallelismRule::classify(kFactsRead, l2 + 1) == Tier::L3Resident);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::classify(kFactsRead, l3) == Tier::L3Resident);

    CRUCIBLE_TEST_REQUIRE(ParallelismRule::classify(kFactsRead, l3 + 1) == Tier::DRAMBound);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::classify(kFactsRead, l3 * 10) == Tier::DRAMBound);
}

// The one question Spawn and Pipeline ask answers yes up to and including
// L2, and no one byte past it.
void test_core_resident_boundary() {
    const std::size_t l2 = loaded_topology().l2_per_core_bytes();
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::is_core_resident(kFactsRead, 0));
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::is_core_resident(kFactsRead, l2));
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::is_core_resident(kFactsRead, l2 + 1));
}

void test_sequential_when_l1_resident() {
    WorkBudget budget{
        .read_bytes = 512,  // well below any L1d
        .write_bytes = 512,
        .item_count = 128,
    };
    const auto dec = ParallelismRule::recommend(kFactsRead, budget);
    CRUCIBLE_TEST_REQUIRE(dec.kind == ParallelismDecision::Kind::Sequential);
    CRUCIBLE_TEST_REQUIRE(dec.factor == 1);
    CRUCIBLE_TEST_REQUIRE(dec.tier == Tier::L1Resident);
    CRUCIBLE_TEST_REQUIRE(!dec.is_parallel());
}

void test_sequential_when_l2_resident() {
    const std::size_t l1d = loaded_topology().l1d_per_core_bytes();
    // Twice L1 is past L1 and still inside L2 on any supported host.
    const std::size_t ws_total = (l1d * 2);

    WorkBudget budget{
        .read_bytes = ws_total / 2,
        .write_bytes = ws_total / 2,
        .item_count = 1024,
    };
    const auto dec = ParallelismRule::recommend(kFactsRead, budget);
    CRUCIBLE_TEST_REQUIRE(dec.kind == ParallelismDecision::Kind::Sequential);
    CRUCIBLE_TEST_REQUIRE(dec.factor == 1);
    CRUCIBLE_TEST_REQUIRE(dec.tier == Tier::L2Resident);
}

// A set of twice L3 on a stated host of 16 CPUs with the start cost of this
// tree is DRAM-bound and parallel.  The host is stated, because on a host
// with a small L3 such a set is too small to pay for the starts of two
// threads.  On this host, the set of this host gives a factor of the ladder.
void test_parallel_when_dram_bound() {
    const fixy::concurrent::HostFacts host{
        .l1d_bytes = std::size_t{32} << 10,
        .l2_bytes = std::size_t{1} << 20,
        .l3_bytes = std::size_t{32} << 20,
        .process_cpus = 16,
        .largest_l3_group_cores = 8,
        .numa_nodes = 2,
        .thread_start_bytes = fixy::concurrent::parallelism_rule_detail::kThreadStartBytes,
    };
    const std::size_t ws = host.l3_bytes * 2;
    const WorkBudget budget{.read_bytes = ws / 2, .write_bytes = ws / 2, .item_count = 1000000};
    const auto dec = ParallelismRule::recommend_for(host, budget);
    CRUCIBLE_TEST_REQUIRE(dec.kind == ParallelismDecision::Kind::Parallel);
    CRUCIBLE_TEST_REQUIRE(dec.factor >= 2);
    CRUCIBLE_TEST_REQUIRE(dec.tier == Tier::DRAMBound);

    const std::size_t local_ws = loaded_topology().l3_instance_bytes() * 2;
    const auto local =
        ParallelismRule::recommend(kFactsRead, WorkBudget{.read_bytes = local_ws / 2, .write_bytes = local_ws / 2});
    CRUCIBLE_TEST_REQUIRE(on_factor_ladder_(local.factor));
    CRUCIBLE_TEST_REQUIRE(local.tier == Tier::DRAMBound);
}

// The start cost of fixy/concurrent/ParallelismRule.h, on a host like the
// bench VM: an L3 of 16 MiB for 8 cores, 9 CPUs for the process, and the start
// cost of this tree, 2.25 MiB.  A walk of 9 MiB stays on the calling thread,
// because two threads cost 4.5 MiB of work and 4.5 MiB of starts, which is not
// less.  A set of 16 MiB gets two threads, and a set of
// 192 MiB gets the cap 8 of the ladder.  The same host with no start cost
// gives the cap of each tier: the 8 cores of the group in L3 and 8 past it, the
// ladder of the 9 CPUs.  A start cost so large
// that no factor pays keeps each set sequential.
void test_start_cost_picks_the_cheapest_factor() {
    fixy::concurrent::HostFacts host{
        .l1d_bytes = std::size_t{32} << 10,
        .l2_bytes = std::size_t{1} << 20,
        .l3_bytes = std::size_t{16} << 20,
        .process_cpus = 9,
        .largest_l3_group_cores = 8,
        .numa_nodes = 2,
        .thread_start_bytes = fixy::concurrent::parallelism_rule_detail::kThreadStartBytes,
    };
    const WorkBudget walk{.read_bytes = std::size_t{6} << 20, .write_bytes = std::size_t{3} << 20};
    const WorkBudget l3_set{.read_bytes = std::size_t{16} << 20};
    const WorkBudget dram_set{.read_bytes = std::size_t{192} << 20};
    CRUCIBLE_TEST_REQUIRE(fixy::concurrent::parallelism_rule_detail::kThreadStartBytes == (std::size_t{9} << 18));
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::host_facts(kFactsRead).thread_start_bytes
                          == fixy::concurrent::parallelism_rule_detail::kThreadStartBytes);
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::recommend_for(host, walk).is_parallel());
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(host, walk).tier == Tier::L3Resident);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(host, l3_set).factor == 2);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(host, dram_set).factor == 8);

    host.thread_start_bytes = 0;
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(host, walk).factor == 8);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(host, l3_set).factor == 8);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(host, dram_set).factor == 8);

    host.thread_start_bytes = std::size_t{1} << 30;
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::recommend_for(host, l3_set).is_parallel());
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::recommend_for(host, dram_set).is_parallel());
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(host, dram_set).order == MemberOrder::near);
}

void test_factor_ladder() {
    static_cast<void>(loaded_topology());
    fixy::concurrent::HostFacts const facts = ParallelismRule::host_facts(kFactsRead);
    std::size_t const group_cap = fixy::min(facts.process_cpus, facts.largest_l3_group_cores);
    std::size_t bad_count = 0;
    for (std::size_t ws_kb = 1; ws_kb <= 1024 * 1024; ws_kb *= 4) {
        const std::size_t ws = ws_kb * 1024;
        WorkBudget budget{
            .read_bytes = ws / 2,
            .write_bytes = ws / 2,
            .item_count = 10000,
        };
        const auto dec = ParallelismRule::recommend(kFactsRead, budget);
        // A set in L3 can also take each core of the group.
        const bool is_group_cap = dec.tier == Tier::L3Resident && dec.factor == group_cap;
        if (!is_group_cap && !on_factor_ladder_(dec.factor)) {
            std::fprintf(stderr, "  OFF-LADDER factor=%zu for ws=%zu\n", dec.factor, ws);
            ++bad_count;
        }
    }
    CRUCIBLE_TEST_REQUIRE(bad_count == 0);
}

void test_kind_matches_factor() {
    const std::size_t l3 = loaded_topology().l3_instance_bytes();
    const WorkBudget budgets[] = {
        {.read_bytes = 128, .write_bytes = 128, .item_count = 32},
        {.read_bytes = 4096, .write_bytes = 4096, .item_count = 1024},
        {.read_bytes = l3 * 2, .write_bytes = 0, .item_count = 1000000},
        {.read_bytes = 1024, .write_bytes = 1024, .item_count = 10000},
    };
    for (const auto& budget : budgets) {
        const auto dec = ParallelismRule::recommend(kFactsRead, budget);
        if (dec.kind == ParallelismDecision::Kind::Sequential) {
            CRUCIBLE_TEST_REQUIRE(dec.factor == 1);
        } else {
            CRUCIBLE_TEST_REQUIRE(dec.factor >= 2);
            CRUCIBLE_TEST_REQUIRE(dec.is_parallel());
        }
    }
}

void test_near_members_for_an_l3_set() {
    // The cores of one L3 instance share it, so the members nearest to the
    // caller run a set that fits one instance, and no more threads than the
    // cores of the group.
    const auto& topo = loaded_topology();
    const std::size_t l2 = topo.l2_per_core_bytes();
    const std::size_t l3 = topo.l3_instance_bytes();
    if (l3 <= l2 * 2) return;  // no room between the tiers on this host

    // Halfway between the two tiers lands inside L3 wherever they sit.
    const std::size_t ws = (l2 + l3) / 2;
    WorkBudget budget{
        .read_bytes = ws / 2,
        .write_bytes = ws / 2,
        .item_count = 1000000,
    };
    const auto dec = ParallelismRule::recommend(kFactsRead, budget);
    if (dec.kind == ParallelismDecision::Kind::Parallel && dec.tier == Tier::L3Resident) {
        CRUCIBLE_TEST_REQUIRE(dec.order == MemberOrder::near);
        CRUCIBLE_TEST_REQUIRE(dec.factor <= ParallelismRule::host_facts(kFactsRead).largest_l3_group_cores);
    }
}

void test_spread_members_for_a_dram_set() {
    const auto& topo = loaded_topology();
    const std::size_t ws = topo.l3_instance_bytes() * 2;
    WorkBudget budget{
        .read_bytes = ws,
        .write_bytes = 0,
        .item_count = 1000000,
    };
    const auto dec = ParallelismRule::recommend(kFactsRead, budget);
    CRUCIBLE_TEST_REQUIRE(dec.order == (dec.is_parallel() ? MemberOrder::spread : MemberOrder::near));
}

void test_starts_spread_near_a_full_l3() {
    // The threads of a call begin near the caller for a set of up to 14 of the 16 MiB of
    // the L3 instance, and spread for one byte more.  A host with no fact gives no near start.
    fixy::concurrent::HostFacts const host{
        .l1d_bytes = std::size_t{32} << 10, .l2_bytes = std::size_t{1} << 20, .l3_bytes = std::size_t{16} << 20};
    const auto order_of = [&host](std::size_t bytes) {
        return ParallelismRule::order_starts_for(host, WorkBudget{.read_bytes = bytes});
    };
    constexpr std::size_t edge = std::size_t{14} << 20;
    CRUCIBLE_TEST_REQUIRE(order_of(0) == MemberOrder::near);
    CRUCIBLE_TEST_REQUIRE(order_of(host.l2_bytes) == MemberOrder::near);
    CRUCIBLE_TEST_REQUIRE(order_of(edge) == MemberOrder::near);
    CRUCIBLE_TEST_REQUIRE(order_of(edge + 1) == MemberOrder::spread);
    CRUCIBLE_TEST_REQUIRE(order_of(~std::size_t{0}) == MemberOrder::spread);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::order_starts_for(fixy::concurrent::HostFacts{}, WorkBudget{.read_bytes = 1})
                          == MemberOrder::spread);
}

void test_determinism() {
    WorkBudget budget{
        .read_bytes = 1000000,
        .write_bytes = 1000000,
        .item_count = 100000,
    };
    const auto first = ParallelismRule::recommend(kFactsRead, budget);
    for (int i = 0; i < 100; ++i) {
        const auto again = ParallelismRule::recommend(kFactsRead, budget);
        CRUCIBLE_TEST_REQUIRE(again.kind == first.kind);
        CRUCIBLE_TEST_REQUIRE(again.factor == first.factor);
        CRUCIBLE_TEST_REQUIRE(again.order == first.order);
        CRUCIBLE_TEST_REQUIRE(again.tier == first.tier);
    }
}

void test_container_cap() {
    const auto& topo = loaded_topology();
    const std::size_t allowed = topo.process_cpu_count();

    // The budget is made far larger than L3 so the factor is driven to its
    // maximum.  Only then does the cap get exercised at all.
    WorkBudget budget{
        .read_bytes = topo.l3_instance_bytes() * 100,
        .write_bytes = 0,
        .item_count = 100000000,
    };
    const auto dec = ParallelismRule::recommend(kFactsRead, budget);
    CRUCIBLE_TEST_REQUIRE(dec.factor <= allowed);
    CRUCIBLE_TEST_REQUIRE(on_factor_ladder_(dec.factor));
}

void test_budget_for_span() {
    const auto budget = ParallelismRule::budget_for_span<std::uint64_t>(/*count=*/1024);
    CRUCIBLE_TEST_REQUIRE(budget.item_count == 1024);
    CRUCIBLE_TEST_REQUIRE(budget.read_bytes == 1024 * sizeof(std::uint64_t));
    CRUCIBLE_TEST_REQUIRE(budget.write_bytes == 1024 * sizeof(std::uint64_t));
}

// A budget whose read and write counts would wrap when added saturates
// instead, so the rule sees a DRAM-bound set and not a tiny one.
void test_saturated_budget_is_not_small() {
    const WorkBudget budget{
        .read_bytes = static_cast<std::size_t>(-1),
        .write_bytes = 2,
        .item_count = 1,
    };
    const auto dec = ParallelismRule::recommend(kFactsRead, budget);
    CRUCIBLE_TEST_REQUIRE(dec.tier == Tier::DRAMBound);
}

// Any budget that fits in L2 must stay sequential.  Splitting such a
// budget across cores costs more in cache traffic than the extra cores
// return, so a parallel answer here is a regression at some call site.
void test_no_regression_invariant() {
    const std::size_t l2 = loaded_topology().l2_per_core_bytes();

    for (std::size_t ws : {std::size_t{0}, std::size_t{256}, std::size_t{4096}, l2 / 2, l2}) {
        for (std::size_t items : {std::size_t{1}, std::size_t{100}, std::size_t{10000}}) {
            WorkBudget budget{
                .read_bytes = ws / 2,
                .write_bytes = ws - ws / 2,
                .item_count = items,
            };
            const auto dec = ParallelismRule::recommend(kFactsRead, budget);
            if (dec.kind != ParallelismDecision::Kind::Sequential) {
                std::fprintf(stderr,
                             "  REGRESSION: parallel chosen for ws=%zu "
                             "items=%zu → factor=%zu tier=%d\n",
                             ws, items, dec.factor, static_cast<int>(dec.tier));
                CRUCIBLE_TEST_REQUIRE(false);
            }
        }
    }
}

// A factor of one is the calling thread alone, so a Parallel decision has a
// factor of two or more.  The sweep gives the rule hosts that this host is
// not: a process of zero, one or some CPUs, a largest L3 group of zero, one
// or some cores, and sets in each tier.
void test_parallel_only_with_two_workers() {
    std::size_t contradictions = 0;
    const ::foundation::core::FixedArray<std::size_t, 6> process_counts{0, 1, 2, 3, 16, 224};
    const ::foundation::core::FixedArray<std::size_t, 4> group_counts{0, 1, 2, 16};
    for (const std::size_t process_cpus : process_counts) {
        for (const std::size_t group_cores : group_counts) {
            const fixy::concurrent::HostFacts host{
                .l1d_bytes = std::size_t{32} << 10,
                .l2_bytes = std::size_t{1} << 20,
                .l3_bytes = std::size_t{32} << 20,
                .process_cpus = process_cpus,
                .largest_l3_group_cores = group_cores,
                .numa_nodes = 2,
            };
            for (std::size_t ws = 1024; ws <= (std::size_t{1} << 32); ws *= 4) {
                const auto dec = ParallelismRule::recommend_for(host, WorkBudget{.read_bytes = ws});
                const bool is_sequential_form = !dec.is_parallel() && dec.factor == 1 && dec.order == MemberOrder::near;
                if (dec.is_parallel() ? dec.factor < 2 : !is_sequential_form) {
                    fixy::report(fixy::Sink::Err,
                                 "  the rule gives factor {} and kind {} for {} bytes, {} process CPUs and an L3 "
                                 "group of {} cores\n",
                                 dec.factor, static_cast<int>(dec.kind), ws, process_cpus, group_cores);
                    ++contradictions;
                }
            }
        }
    }
    CRUCIBLE_TEST_REQUIRE(contradictions == 0);
}

// The two hosts of one usable CPU for a set past L2: a process of one CPU,
// and a largest L3 group of one core for a set that fits L3.
void test_one_cpu_hosts_stay_sequential() {
    const fixy::concurrent::HostFacts one_cpu{
        .l1d_bytes = std::size_t{32} << 10,
        .l2_bytes = std::size_t{1} << 20,
        .l3_bytes = std::size_t{32} << 20,
        .process_cpus = 1,
        .largest_l3_group_cores = 8,
        .numa_nodes = 2,
    };
    const fixy::concurrent::HostFacts group_of_one{
        .l1d_bytes = std::size_t{32} << 10,
        .l2_bytes = std::size_t{1} << 20,
        .l3_bytes = std::size_t{32} << 20,
        .process_cpus = 16,
        .largest_l3_group_cores = 1,
        .numa_nodes = 2,
    };
    const WorkBudget l3_set{.read_bytes = std::size_t{8} << 20};
    const WorkBudget dram_set{.read_bytes = std::size_t{256} << 20};

    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::recommend_for(one_cpu, l3_set).is_parallel());
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::recommend_for(one_cpu, dram_set).is_parallel());
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(one_cpu, dram_set).tier == Tier::DRAMBound);
    CRUCIBLE_TEST_REQUIRE(!ParallelismRule::recommend_for(group_of_one, l3_set).is_parallel());
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(group_of_one, l3_set).tier == Tier::L3Resident);
    CRUCIBLE_TEST_REQUIRE(ParallelismRule::recommend_for(group_of_one, dram_set).factor == 16);
}

void run_test(const char* name, void (*body)()) {
    const int failed_before = total_failed;
    body();
    std::fprintf(stderr, "  %s: %s\n", name, total_failed == failed_before ? "PASSED" : "FAILED");
}

}  // namespace

int main() {
    std::fprintf(stderr, "test_parallelism_rule:\n");

    run_test("fallback facts before the load", test_fallback_before_the_load);

    // The summary comes first because every result below depends on the
    // host topology and cannot be read without it.
    loaded_topology().log_summary();

    run_test("classify boundaries", test_classify_boundaries);
    run_test("core-resident boundary", test_core_resident_boundary);
    run_test("sequential when L1-resident", test_sequential_when_l1_resident);
    run_test("sequential when L2-resident", test_sequential_when_l2_resident);
    run_test("parallel when DRAM-bound", test_parallel_when_dram_bound);
    run_test("factor always on ladder", test_factor_ladder);
    run_test("Sequential iff factor==1", test_kind_matches_factor);
    run_test("near members for an L3 set", test_near_members_for_an_l3_set);
    run_test("spread members for a DRAM set", test_spread_members_for_a_dram_set);
    run_test("starts spread near a full L3", test_starts_spread_near_a_full_l3);
    run_test("determinism", test_determinism);
    run_test("container-aware factor cap", test_container_cap);
    run_test("budget_for_span helper", test_budget_for_span);
    run_test("saturated budget is not small", test_saturated_budget_is_not_small);
    run_test("no-regression invariant", test_no_regression_invariant);
    run_test("Parallel only with two workers", test_parallel_only_with_two_workers);
    run_test("one-CPU hosts stay sequential", test_one_cpu_hosts_stay_sequential);
    run_test("the start cost picks the cheapest factor", test_start_cost_picks_the_cheapest_factor);

    std::fprintf(stderr, "\n%d failed\n", total_failed);
    return total_failed == 0 ? 0 : 1;
}
