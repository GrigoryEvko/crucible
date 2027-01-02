// Independent parts of a loop run joins on the host of the loop.  Each of them ends, because no
// half can wait for the other one (the independent halves of fixy/concurrent/WorkerPool.h).
//
// The loop has more parts than the host has seats, so each member can be inside a join at one
// time, and then no member is free to take a half.  Two halves that wait for each other would
// never end here.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>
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
// No L3 cache holds the set, so the parallelism rule gives the loop more than one range.
constexpr ::fixy::concurrent::WorkBudget kBudget{.read_bytes = std::size_t{1} << 40U};

struct Parts {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

[[nodiscard]] ::fixy::HeapArray<Count> make_zeros(std::size_t count) noexcept {
    return ::fixy::mint_heap_array(eff::testing::test().alloc,
                                   ::fixy::HeapCount<Count>::expect_fits(count, "the run of the test fits"), Count{0});
}

// The leaves of a tree of joins of the depth, as the sum of the values of its halves.
template <class Worker>
[[nodiscard]] Count count_leaves(Worker& worker, std::uint32_t depth) noexcept {
    if (depth == 0) return 1;
    auto const [near, far] = worker.join([depth](Worker& left) noexcept { return count_leaves(left, depth - 1); },
                                         [depth](Worker& right) noexcept { return count_leaves(right, depth - 1); });
    return near + far;
}

// Each part of a loop runs a tree of joins on the host of the loop, 100 times.
template <std::size_t PartCount, class Host>
[[nodiscard]] bool ends_each_join(Host const& host) {
    constexpr std::uint32_t kDepth = 4;
    for (std::uint32_t round = 0; round < 100; ++round) {
        ::fixy::HeapArray<Count> const leaves =
            ::fixy::with_region<Parts>(make_zeros(PartCount), [&host](auto region) noexcept {
                auto const run_joins = [&host](auto shard, auto) noexcept {
                    for (Count& element : shard)
                        element = host.run(grant_loop(), [](typename Host::Worker& worker) noexcept {
                            return count_leaves(worker, kDepth);
                        });
                };
                return spawn::mint_parallel_for<PartCount>(grant_loop(), spawn::independent_parts(host), kBudget,
                                                           std::move(region), spawn::reads(), run_joins);
            });
        for (Count const count : leaves)
            if (count != Count{1} << kDepth) return false;
    }
    return true;
}

[[nodiscard]] bool ends_the_joins_of_one_seat() {
    using OneSeat = ::fixy::concurrent::PoolHost<1, 2>;
    ::fixy::Box<OneSeat> const host = ::fixy::concurrent::mint_pool_host<1, 2>(
                                          pool_host_rig::HostCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                          ::fixy::concurrent::WorkerPlan<1>::flat(::fixy::concurrent::WorkerCount{1}))
                                          .expect("the test starts the one seat of its host");
    return ends_each_join<2>(*host);
}

[[nodiscard]] bool ends_the_joins_of_more_parts_than_seats() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    return ends_each_join<pool_host_rig::kSeats + 1>(*host);
}

}  // namespace

int main() {
    CRUCIBLE_TEST_ASSERT(kTest, ends_the_joins_of_one_seat());
    CRUCIBLE_TEST_ASSERT(kTest, ends_the_joins_of_more_parts_than_seats());
    ::fixy::check::pass(kTest, "test_nested_joins: all tests passed\n");
    return 0;
}
