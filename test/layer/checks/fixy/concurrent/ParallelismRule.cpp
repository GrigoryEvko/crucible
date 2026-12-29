// The compile-time checks of fixy/concurrent/ParallelismRule.h.

#include <fixy/concurrent/ParallelismRule.h>

#include <foundation/core/Number.h>

#include <cstddef>
#include <type_traits>

namespace fixy::concurrent {

namespace detail::parallelism_rule_self_test {

namespace ladder = parallelism_rule_detail;

inline constexpr std::size_t kMaxSize = ::foundation::core::max_of<std::size_t>;

// The ladder rounds down and tops out at the ceiling.
static_assert(ladder::round_to_factor_ladder(0) == 1);
static_assert(ladder::round_to_factor_ladder(1) == 1);
static_assert(ladder::round_to_factor_ladder(3) == 2);
static_assert(ladder::round_to_factor_ladder(7) == 4);
static_assert(ladder::round_to_factor_ladder(15) == 8);
static_assert(ladder::round_to_factor_ladder(16) == ladder::kMaxFactor);
static_assert(ladder::round_to_factor_ladder(kMaxSize) == ladder::kMaxFactor);

// Design note 1: neither the sum nor the product wraps.
static_assert(WorkBudget{.read_bytes = kMaxSize, .write_bytes = 1}.working_set_bytes() == kMaxSize);
static_assert(WorkBudget{.read_bytes = 3, .write_bytes = 4}.working_set_bytes() == 7);
static_assert(ParallelismRule::budget_for_span<std::uint64_t>(kMaxSize / 2).read_bytes == kMaxSize);
static_assert(ParallelismRule::budget_for_span<std::uint64_t>(1024).write_bytes == 1024 * sizeof(std::uint64_t));
static_assert(ParallelismRule::budget_for_span<std::uint64_t>(1024).item_count == 1024);

// A default decision is the sequential one.
static_assert(!ParallelismDecision{}.is_parallel());
static_assert(ParallelismDecision{}.factor == 1);

// A factor of one is the sequential decision.  A process of one CPU, or a
// largest L3 group of one core, gives it for a set past L2.
inline constexpr HostFacts kOneCpu{.l1d_bytes = 32 << 10,
                                   .l2_bytes = 1 << 20,
                                   .l3_bytes = 32 << 20,
                                   .process_cpus = 1,
                                   .largest_l3_group_cores = 8,
                                   .numa_nodes = 2};
inline constexpr HostFacts kGroupOfOne{.l1d_bytes = 32 << 10,
                                       .l2_bytes = 1 << 20,
                                       .l3_bytes = 32 << 20,
                                       .process_cpus = 16,
                                       .largest_l3_group_cores = 1,
                                       .numa_nodes = 2};
inline constexpr WorkBudget kL3Set{.read_bytes = 8 << 20, .write_bytes = 0};
inline constexpr WorkBudget kDramSet{.read_bytes = std::size_t{256} << 20, .write_bytes = 0};
static_assert(!ParallelismRule::recommend_for(kOneCpu, kL3Set).is_parallel());
static_assert(ParallelismRule::recommend_for(kOneCpu, kL3Set).factor == 1);
static_assert(ParallelismRule::recommend_for(kOneCpu, kL3Set).tier == Tier::L3Resident);
static_assert(!ParallelismRule::recommend_for(kOneCpu, kDramSet).is_parallel());
static_assert(ParallelismRule::recommend_for(kOneCpu, kDramSet).order == MemberOrder::near);
static_assert(!ParallelismRule::recommend_for(kGroupOfOne, kL3Set).is_parallel());
static_assert(ParallelismRule::recommend_for(kGroupOfOne, kDramSet).factor == 16);
static_assert(ParallelismRule::recommend_for(kGroupOfOne, kDramSet).order == MemberOrder::spread);

// Design note 4: a set whose work does not pay for the starts of two threads
// stays sequential, and the start cost picks the factor with the least cost.
// The host is the bench VM: an L3 of 16 MiB for 8 cores, and 9 CPUs.
inline constexpr HostFacts kStartCostHost{.l1d_bytes = 32 << 10,
                                          .l2_bytes = 1 << 20,
                                          .l3_bytes = 16 << 20,
                                          .process_cpus = 9,
                                          .largest_l3_group_cores = 8,
                                          .numa_nodes = 2,
                                          .thread_start_bytes = ladder::kThreadStartBytes};
inline constexpr WorkBudget kWalk{.read_bytes = 6 << 20, .write_bytes = 3 << 20};
static_assert(!ParallelismRule::recommend_for(kStartCostHost, kWalk).is_parallel());
static_assert(ParallelismRule::recommend_for(kStartCostHost, WorkBudget{.read_bytes = 16 << 20}).factor == 2);
static_assert(ParallelismRule::recommend_for(kStartCostHost, WorkBudget{.read_bytes = std::size_t{192} << 20}).factor
              == 8);

// A unit on a worker of a pool costs a join and no start, so the walk that a
// start keeps sequential runs at the cap of its tier.
static_assert(apply_pool_join_cost(kStartCostHost).thread_start_bytes == ladder::kPoolJoinBytes);
static_assert(ParallelismRule::recommend_for(apply_pool_join_cost(kStartCostHost), kWalk).factor == 8);

// The cap of a set that fits one L3 instance is the count of the cores of the
// group, also a count that is no power of two, and never more than the CPUs of
// the process.  Beyond L3 the cap stays a power of two.
[[nodiscard]] consteval HostFacts host_with_group_of(std::size_t cores, std::size_t process_cpus) noexcept {
    HostFacts host = apply_pool_join_cost(kStartCostHost);
    host.largest_l3_group_cores = cores;
    host.process_cpus = process_cpus;
    return host;
}
static_assert(ParallelismRule::recommend_for(host_with_group_of(6, 48), kWalk).factor == 6);
static_assert(ParallelismRule::recommend_for(host_with_group_of(12, 48), kWalk).factor == 12);
static_assert(ParallelismRule::recommend_for(host_with_group_of(12, 7), kWalk).factor == 7);
static_assert(ParallelismRule::recommend_for(host_with_group_of(6, 7), kDramSet).factor == 4);
// The joins bound the factor of a small set below the cap: 1.25 MiB costs the
// same with 4 and with 8 workers, so the rule takes 4, and a larger set takes 8.
inline constexpr std::size_t kEqualCost = std::size_t{5} << 18;
static_assert(ParallelismRule::recommend_for(host_with_group_of(8, 48), WorkBudget{.read_bytes = kEqualCost}).factor
              == 4);
static_assert(
    ParallelismRule::recommend_for(host_with_group_of(8, 48), WorkBudget{.read_bytes = kEqualCost + 64}).factor == 8);

static_assert(is_core_private_tier(Tier::L1Resident));
static_assert(is_core_private_tier(Tier::L2Resident));
static_assert(!is_core_private_tier(Tier::L3Resident));
static_assert(!is_core_private_tier(Tier::DRAMBound));

// The count of the threads: own_threads gives one thread for a set in the
// private cache of one core and a thread for each part else, and pool_loop
// gives the factor with the cost of a pool join, never more than the parts.
static_assert(ParallelismRule::count_threads_for(kStartCostHost, PartShape::own_threads,
                                                 WorkBudget{.read_bytes = 64 << 10}, 4)
              == 1);
static_assert(ParallelismRule::count_threads_for(kStartCostHost, PartShape::own_threads, kWalk, 4) == 4);
static_assert(ParallelismRule::count_threads_for(kStartCostHost, PartShape::pool_loop, kWalk, 16) == 8);
static_assert(ParallelismRule::count_threads_for(kStartCostHost, PartShape::pool_loop, kWalk, 2) == 2);
static_assert(ParallelismRule::count_threads_for(kStartCostHost, PartShape::pool_loop,
                                                 WorkBudget{.read_bytes = 64 << 10}, 8)
              == 1);

// child_threads gives a thread for each child only when the work pays for the start of
// each one.  With the start at 2.25 MiB, two children pay above 9 MiB, 4 above 12 MiB and 8
// above 144 / 7 MiB, which is 20.6 MiB.  One child never pays, and neither does a process of
// one CPU.  Two CPUs run 4 children in two turns, so 4 children pay above 18 MiB there.
[[nodiscard]] consteval std::size_t count_child_threads(HostFacts const& host, std::size_t mebibytes,
                                                        std::size_t children) noexcept {
    return ParallelismRule::count_threads_for(host, PartShape::child_threads, WorkBudget{.read_bytes = mebibytes << 20},
                                              children);
}
[[nodiscard]] consteval HostFacts start_cost_host_with(std::size_t process_cpus) noexcept {
    HostFacts host = kStartCostHost;
    host.process_cpus = process_cpus;
    return host;
}
static_assert(count_child_threads(kStartCostHost, 9, 2) == 1 && count_child_threads(kStartCostHost, 10, 2) == 2);
static_assert(count_child_threads(kStartCostHost, 12, 4) == 1 && count_child_threads(kStartCostHost, 13, 4) == 4);
static_assert(count_child_threads(kStartCostHost, 20, 8) == 1 && count_child_threads(kStartCostHost, 21, 8) == 8);
static_assert(count_child_threads(start_cost_host_with(2), 18, 4) == 1
              && count_child_threads(start_cost_host_with(2), 19, 4) == 4);
static_assert(count_child_threads(kStartCostHost, 1024, 1) == 1 && count_child_threads(kStartCostHost, 1024, 0) == 1);
static_assert(count_child_threads(start_cost_host_with(1), 1024, 2) == 1
              && count_child_threads(start_cost_host_with(0), 1024, 2) == 1);

// For two children, the shape and the factor of the rule give one answer at each size.
consteval bool agrees_with_the_factor_for_two() {
    for (std::size_t mebibytes = 0; mebibytes <= 64; ++mebibytes) {
        bool const is_parallel =
            ParallelismRule::recommend_for(kStartCostHost, WorkBudget{.read_bytes = mebibytes << 20}).is_parallel();
        if (is_parallel != (count_child_threads(kStartCostHost, mebibytes, 2) == 2)) return false;
    }
    return true;
}
static_assert(agrees_with_the_factor_for_two());

// A set in the private cache of one core stays there, also when a start costs nothing.  A
// larger one then gets its threads.
[[nodiscard]] consteval HostFacts host_of_free_starts() noexcept {
    HostFacts host = kStartCostHost;
    host.thread_start_bytes = 0;
    return host;
}
static_assert(count_child_threads(host_of_free_starts(), 1, 4) == 1
              && count_child_threads(host_of_free_starts(), 2, 4) == 4);

// The shape of the call of a loop: the near members for a set in L3, the spread
// ones for a set that the memory feeds, and the calling thread alone for a small
// set.  The order does not depend on the count of the parts.
[[nodiscard]] consteval bool gives_shape(WorkBudget budget, std::size_t parts, std::uint32_t ranges,
                                         MemberOrder order) noexcept {
    CallShape const shape = ParallelismRule::shape_loop_for(kStartCostHost, budget, parts);
    return shape.most_ranges.raw() == ranges && shape.order == order;
}
static_assert(gives_shape(kWalk, 16, 8, MemberOrder::near));
static_assert(gives_shape(kDramSet, 16, 8, MemberOrder::spread));
static_assert(gives_shape(kDramSet, 3, 3, MemberOrder::spread));
static_assert(gives_shape(WorkBudget{.read_bytes = 64 << 10}, 16, 1, MemberOrder::near));

// A read of the facts, of a tier or of a decision of this host takes the bare
// tag of Nondet, and the count door gives a count only.
template <class Rule>
concept ReadsFactsWithNoTag = requires { Rule::host_facts(); };
template <class Rule>
concept DecidesWithNoTag = requires(WorkBudget budget) { Rule::recommend(budget); };
static_assert(!ReadsFactsWithNoTag<ParallelismRule> && !DecidesWithNoTag<ParallelismRule>);
static_assert(
    std::is_same_v<decltype(ParallelismRule::count_threads(PartShape::pool_loop, WorkBudget{}, 4)), std::size_t>);

}  // namespace detail::parallelism_rule_self_test

}  // namespace fixy::concurrent
