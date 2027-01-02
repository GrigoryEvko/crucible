// An independent part runs a loop of independent parts of its own on the host of the outer
// loop, and it adds its progress to a tally.  Both classes state lends_no_wait{} of
// foundation/Transfer.h, so the gate of independent parts passes them.
//
// The outer loop has more shards than the host has caller slots, so some inner loops find
// each slot claimed and run alone on the thread of their part.  Each inner loop ends, and
// each element of both loops gets one write.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Sharded.h>
#include <foundation/effects/Effect.h>

#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace spawn = ::fixy::spawn;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
using Count = std::uint64_t;
using LoopCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;
[[nodiscard]] constexpr LoopCtx grant_loop() noexcept { return LoopCtx{eff::testing::bg()}; }

constexpr std::size_t kOuterShards = pool_host_rig::kSlots * 4;
constexpr std::uint32_t kInnerShards = 16;
constexpr std::size_t kInnerElements = 1000;
// No L3 cache holds the set, so the parallelism rule gives each loop more than one range.
constexpr ::fixy::concurrent::WorkBudget kBudget{.read_bytes = std::size_t{1} << 40U};

struct Outer {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};
struct Inner {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

[[nodiscard]] ::fixy::HeapArray<Count> make_zeros(std::size_t count) noexcept {
    return ::fixy::mint_heap_array(eff::testing::test().alloc,
                                   ::fixy::HeapCount<Count>::expect_fits(count, "the run of the test fits"), Count{0});
}

[[nodiscard]] Count sum_of(::fixy::HeapArray<Count> const& run) noexcept {
    Count sum = 0;
    for (Count const element : run)
        sum += element;
    return sum;
}

// The sum of the elements after a loop that adds one to each of them.
[[nodiscard]] Count run_an_inner_loop(pool_host_rig::Host const& host, ::foundation::ShardedTally const& tally) {
    return sum_of(::fixy::with_region<Inner>(make_zeros(kInnerElements), [&host, &tally](auto region) noexcept {
        return spawn::mint_parallel_for_n(grant_loop(), spawn::independent_parts(host), kBudget, std::move(region),
                                          spawn::ShardCount{kInnerShards}, spawn::reads(),
                                          [&tally](auto shard, auto) noexcept {
                                              for (Count& element : shard)
                                                  ++element;
                                              tally.add(shard.size());
                                          });
    }));
}

[[nodiscard]] bool ends_each_nested_loop() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ::foundation::ShardedTally const tally{};
    Count const sum =
        sum_of(::fixy::with_region<Outer>(make_zeros(kOuterShards), [&host, &tally](auto region) noexcept {
            auto const run_inner = [&seats = *host, &tally](auto shard, auto) noexcept {
                for (Count& element : shard)
                    element = run_an_inner_loop(seats, tally);
            };
            return spawn::mint_parallel_for<kOuterShards>(grant_loop(), spawn::independent_parts(*host), kBudget,
                                                          std::move(region), spawn::reads(), run_inner);
        }));
    constexpr Count written = Count{kOuterShards} * kInnerElements;
    return sum == written && tally.read(eff::testing::test().nondet) == written;
}

}  // namespace

int main() {
    CRUCIBLE_TEST_ASSERT(kTest, ends_each_nested_loop());
    ::fixy::check::pass(kTest, "test_nested_independent_loops: all tests passed\n");
    return 0;
}
