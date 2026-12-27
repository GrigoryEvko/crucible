// The host facts of fixy/concurrent/ParallelismRule.h change the speed of a
// parallel door and never its bits.  Before the load, the rule reads the
// fallback facts of one CPU, and each decision is sequential.  After the load,
// the rule reads this host, and a large budget can run on many threads.  The
// test runs the same parallel_for work and the same pipeline work under each
// set of facts, and it compares the results bit for bit.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/Spawn.h>
#include <fixy/concurrent/Stage.h>
#include <foundation/effects/Effect.h>

#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace spawn = ::fixy::spawn;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The bare tag of Nondet of each read of the facts of the host.
constexpr eff::cap::Nondet kFactsRead = eff::testing::test().nondet;

// The parallel_for runs its independent shards on the seats of a host, and
// the calling thread parks on the joins of the host, so its context owns
// Block.
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;

// The tag of the regions of the region scope door.
struct RegionWhole {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

// The elements of the work: 8 MiB of doubles, past the fallback L2.
constexpr std::size_t kCount = std::size_t{1} << 20;
constexpr std::size_t kShards = 8;

// A budget past the L3 of each host, so the rule on the loaded facts of a
// host of many CPUs chooses the parallel arm.
constexpr cc::WorkBudget kDramBudget{.read_bytes = std::size_t{1} << 31, .write_bytes = 0, .item_count = kCount};

// The value of an element: a chain of rounded operations on its start value,
// which the order of the threads cannot change.
[[nodiscard]] double value_of(double start) noexcept {
    double value = start * 0.1;
    for (int step = 0; step < 8; ++step) {
        value = value * 1.000000119 + 0.5 / (1.0 + value);
    }
    return value;
}

// The bits of the work of parallel_for, summed with a rotation so that a
// change of one element or of the order of two elements changes the sum.
// Complexity: linear in the elements.
[[nodiscard]] std::uint64_t run_parallel_for(pool_host_rig::Host const& host) noexcept {
    BgCtx ctx{eff::testing::bg()};
    auto [first, storage] = ::fixy::with_region<RegionWhole>(
        ::fixy::mint_heap_array_with<double>(
            eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kCount>(),
            [](std::size_t position) noexcept { return static_cast<double>(position); }),
        [&ctx, &host](auto region) noexcept {
            auto whole =
                spawn::mint_parallel_for<kShards>(ctx, spawn::independent_parts(host), kDramBudget, std::move(region),
                                                  spawn::reads(), [](auto shard, auto) noexcept {
                                                      for (double& element : shard) {
                                                          element = value_of(element);
                                                      }
                                                  });
            std::size_t const count = whole.size();
            return ::fixy::Record{count, std::move(whole)};
        });
    static_cast<void>(first);
    std::uint64_t digest = 0;
    for (double const element : storage) {
        std::uint64_t const bits = ::fixy::bit_cast<std::uint64_t>(element);
        digest = ((digest << 7) | (digest >> 57)) ^ bits;
    }
    return digest;
}

// The stages of the pipeline name one channel, as the stages of
// test_pipeline_dispatch do.
struct DoubleChannel {};

struct Consumer {
    using channel_type = DoubleChannel;
    static constexpr std::size_t per_call_working_set = std::size_t{10} << 20;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::foundation::core::Option<double> try_pop() noexcept {
        return ::foundation::core::Option<double>::some(1.0);
    }
};

struct Producer {
    using channel_type = DoubleChannel;
    static constexpr std::size_t per_call_working_set = std::size_t{10} << 20;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(double const&) noexcept { return true; }
};

// The result of each stage.  Each stage writes its own slot, and the join of
// the run orders each write before the read of the test.
::fixy::Atomic<std::uint64_t> first_stage_bits{0};
::fixy::Atomic<std::uint64_t> second_stage_bits{0};

// The stages under the foreground context set no mask.
constexpr cc::keeps_cpus_of_starter kForegroundStage{"a foreground stage of this test sets no mask"};

[[= kForegroundStage]] void first_stage(Consumer&&, Producer&&) noexcept {
    first_stage_bits.store_release(::fixy::bit_cast<std::uint64_t>(value_of(17.0)));
}

[[= kForegroundStage]] void second_stage(Consumer&&, Producer&&) noexcept {
    second_stage_bits.store_release(::fixy::bit_cast<std::uint64_t>(value_of(4099.0)));
}

// The bits of the work of the pipeline.
[[nodiscard]] std::uint64_t run_pipeline() noexcept {
    first_stage_bits.store_release(0);
    second_stage_bits.store_release(0);
    ::fixy::HotFgCtx ctx = eff::testing::foreground();
    ::fixy::BgDrainCtx const coordinator{eff::testing::bg()};
    auto first = cc::mint_stage<&first_stage>(ctx, Consumer{}, Producer{});
    auto second = cc::mint_stage<&second_stage>(ctx, Consumer{}, Producer{});
    auto pipeline = cc::mint_pipeline(coordinator, std::move(first), std::move(second));
    CRUCIBLE_TEST_ASSERT(kTest, std::move(pipeline).run(coordinator).is_ok());
    return first_stage_bits.load_acquire() ^ (second_stage_bits.load_acquire() << 1);
}

void test_the_facts_change_no_bit() {
    CRUCIBLE_TEST_ASSERT(kTest, !cc::ParallelismRule::are_host_facts_loaded(kFactsRead));
    CRUCIBLE_TEST_ASSERT(kTest, !cc::ParallelismRule::recommend(kFactsRead, kDramBudget).is_parallel());
    ::fixy::Box<pool_host_rig::Host> const pool = pool_host_rig::mint_host();
    std::uint64_t const fallback_for = run_parallel_for(*pool);
    std::uint64_t const fallback_pipeline = run_pipeline();

    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    cc::HostFacts const host = cc::ParallelismRule::load_host_facts(startup);
    CRUCIBLE_TEST_ASSERT(kTest, cc::ParallelismRule::are_host_facts_loaded(kFactsRead));
    std::uint64_t const loaded_for = run_parallel_for(*pool);
    std::uint64_t const loaded_pipeline = run_pipeline();

    CRUCIBLE_TEST_ASSERT(kTest, fallback_for == loaded_for);
    CRUCIBLE_TEST_ASSERT(kTest, fallback_pipeline == loaded_pipeline);
    ::fixy::check::pass(kTest, "  the host facts change no bit ({} CPUs, parallel after the load: {}): PASSED\n",
                        host.process_cpus,
                        cc::ParallelismRule::recommend(kFactsRead, kDramBudget).is_parallel() ? 1 : 0);
}

}  // namespace

int main() {
    test_the_facts_change_no_bit();
    return 0;
}
