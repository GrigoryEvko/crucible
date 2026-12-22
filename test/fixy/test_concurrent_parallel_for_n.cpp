// Tests of mint_parallel_for_n of fixy/concurrent/Spawn.h: a loop over a
// region cut into a count of shards at run time.
//
// Each shard adds one more than its index to each of its elements, so the
// region after the loop names the shard of each element.  Each count of
// shards, from one to more shards than elements, gives the cut of
// shard_start: each element in one shard, the first of each shard at its
// ShardSpot, and no call for a shard of no element.  The loop runs on waiting
// parts of a range for each shard and of 16 ranges, and on independent parts
// of a host, with the count of the parallelism rule and with a stated count
// of 8 ranges.  Shards that wait on each other end on waiting parts, and a
// call of more shards than the ranges of its waiting parts ends the process.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace spawn = ::fixy::spawn;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;

// The tag of the region that the shards write.
struct Cells {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

constexpr std::size_t kElements = 10007;

// Runs the loop of count shards on the parts over a fresh region, and gives
// true when each element holds one more than the index of its shard, each
// call got the first element of its shard, and each shard of an element got
// one call.
template <class Parts>
[[nodiscard]] bool loop_cuts_by_shard_start(Parts const& parts, std::uint32_t count) noexcept {
    BgCtx const ctx{eff::testing::bg()};
    ::fixy::Atomic<std::uint64_t> calls{0};
    ::fixy::Atomic<std::uint64_t> misplaced{0};
    auto [is_cut, storage] = ::fixy::with_region<Cells>(
        ::fixy::mint_heap_array(eff::testing::test().alloc, ::fixy::HeapCount<std::size_t>::constant<kElements>(),
                                std::size_t{0}),
        [&ctx, &parts, count, &calls, &misplaced](auto region) noexcept {
            auto whole = spawn::mint_parallel_for_n(
                ctx, parts, ::fixy::concurrent::WorkBudget{.read_bytes = 1 << 20}, std::move(region),
                spawn::ShardCount{count}, spawn::reads(), [&calls, &misplaced, count](auto shard, auto spot) noexcept {
                    static_cast<void>(calls.fetch_add_acq_rel(1));
                    if (spot.first() != ::foundation::core::shard_start(kElements, count, spot.index())) {
                        static_cast<void>(misplaced.fetch_add_acq_rel(1));
                    }
                    for (std::size_t& element : shard) {
                        element += spot.index() + 1;
                    }
                });
            return ::fixy::Record{whole.size() == kElements, std::move(whole)};
        });
    std::uint64_t const shards_with_elements = count < kElements ? count : kElements;
    bool is_each_in_its_shard = true;
    std::size_t index = 0;
    std::size_t shard = 0;
    for (std::size_t const value : storage) {
        while (::foundation::core::shard_start(kElements, count, shard + 1) <= index) {
            ++shard;
        }
        is_each_in_its_shard = is_each_in_its_shard && value == shard + 1;
        ++index;
    }
    return is_cut && is_each_in_its_shard && misplaced.load_acquire() == 0
        && calls.load_acquire() == shards_with_elements;
}

constexpr ::fixy::FixedArray<std::uint32_t, 6> kCounts{1, 2, 3, 7, 64, 20000};

// The counts of shards of waiting parts: at most the cap of their ranges.
constexpr ::fixy::FixedArray<std::uint32_t, 5> kWaitingCounts{1, 2, 3, 7, 16};

void test_waiting_parts_cut_by_shard_start() {
    for (std::uint32_t const count : kWaitingCounts) {
        CRUCIBLE_TEST_ASSERT(
            kTest, loop_cuts_by_shard_start(spawn::waiting_parts(::fixy::concurrent::RangeCount{count}), count));
        CRUCIBLE_TEST_ASSERT(kTest,
                             loop_cuts_by_shard_start(spawn::waiting_parts(::fixy::concurrent::RangeCount{16}), count));
    }
    ::fixy::check::pass(kTest, "  waiting parts of a range for each shard cut each count of shards by shard_start\n");
}

// Runs a loop of shards that wait on each other on the parts: each shard
// arrives, then spins until each shard arrived.  It ends only when each shard
// has a thread of its own.
template <class Parts>
[[nodiscard]] bool run_shards_that_wait(Parts const& parts, std::uint32_t count) noexcept {
    BgCtx const ctx{eff::testing::bg()};
    ::fixy::Atomic<std::uint64_t> arrived{0};
    auto [is_whole, storage] = ::fixy::with_region<Cells>(
        ::fixy::mint_heap_array(
            eff::testing::test().alloc,
            ::fixy::HeapCount<std::size_t>::expect_fits(count, "the count of the test fits a layout"), std::size_t{0}),
        [&ctx, &parts, count, &arrived](auto region) noexcept {
            auto whole = spawn::mint_parallel_for_n(ctx, parts, ::fixy::concurrent::WorkBudget{.read_bytes = 64},
                                                    std::move(region), spawn::ShardCount{count}, spawn::reads(),
                                                    [&arrived, count](auto shard, auto spot) noexcept {
                                                        static_cast<void>(arrived.fetch_add_acq_rel(1));
                                                        while (arrived.load_acquire() < count) {
                                                            CRUCIBLE_SPIN_PAUSE;
                                                        }
                                                        for (std::size_t& element : shard) {
                                                            element = spot.index() + 1;
                                                        }
                                                    });
            return ::fixy::Record{whole.size() == count, std::move(whole)};
        });
    std::size_t expected = 1;
    bool is_each_set = true;
    for (std::size_t const value : storage) {
        is_each_set = is_each_set && value == expected;
        ++expected;
    }
    return is_whole && is_each_set && arrived.load_acquire() == count;
}

// Shards that wait on each other end on waiting parts of a range for each
// shard, also on parts of more ranges than shards.
void test_waiting_shards_wait_on_each_other() {
    CRUCIBLE_TEST_ASSERT(kTest, run_shards_that_wait(spawn::waiting_parts(::fixy::concurrent::RangeCount{2}), 2));
    CRUCIBLE_TEST_ASSERT(kTest, run_shards_that_wait(spawn::waiting_parts(::fixy::concurrent::RangeCount{16}), 4));
    ::fixy::check::pass(kTest, "  shards that wait on each other each take a thread of their own\n");
}

// The default waiting parts state one range, so a loop of two shards that
// wait on each other ends the process, where one thread for both would never
// end.
void run_two_shards_on_one_range() noexcept { static_cast<void>(run_shards_that_wait(spawn::waiting_parts(), 2)); }

void test_independent_parts_cut_by_shard_start() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    for (std::uint32_t const count : kCounts) {
        CRUCIBLE_TEST_ASSERT(kTest, loop_cuts_by_shard_start(spawn::independent_parts(*host), count));
        CRUCIBLE_TEST_ASSERT(
            kTest,
            loop_cuts_by_shard_start(
                spawn::independent_parts_of_shape(
                    kTest, *host, ::fixy::concurrent::CallShape{.most_ranges = ::fixy::concurrent::RangeCount{8}}),
                count));
    }
    ::fixy::check::pass(kTest, "  independent parts of a host cut each count of shards by shard_start\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_concurrent_parallel_for_n:\n");
    // The death case runs while the process has one thread.
    ::fixy::check::expect_dies(kTest, run_two_shards_on_one_range,
                               ::fixy::TextView{"parts.ranges().raw() >= shards.raw()"});
    test_waiting_parts_cut_by_shard_start();
    test_waiting_shards_wait_on_each_other();
    test_independent_parts_cut_by_shard_start();
    ::fixy::check::pass(kTest, "test_concurrent_parallel_for_n: ALL PASSED\n");
    return 0;
}
