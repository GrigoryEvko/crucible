// Tests of mint_parallel_for_n of fixy/concurrent/Spawn.h: a loop over a
// region cut into a count of shards at run time.
//
// Each shard writes its index, its first position and one more call into each of
// its elements, so the region after the loop names the shard of each element.
// Each count of shards, from one to more shards than elements, gives the cut of
// shard_start: each element in one shard with one call, and the first of each
// shard at its ShardSpot.  The loop runs on waiting parts, and on independent
// parts of a host, with the count of the parallelism rule and with a stated count
// of 8 ranges.  Shards that wait on each other end on waiting parts, also when a
// shard holds no element, and a call of more waiting shards than the most threads
// of a loop ends the process.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/Platform.h>
#include <foundation/Sharded.h>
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

// What the shard of an element writes into it.
struct Mark {
    std::size_t shard = 0;
    std::size_t first = 0;
    std::size_t calls = 0;
};

// Runs the loop of count shards on the parts over a fresh region, and gives
// true when each element holds the index of its shard, the first position of that
// shard, and one call.  A tally counts the calls: one for each waiting shard, and one
// for each independent shard that holds an element.
template <class Parts>
[[nodiscard]] bool loop_cuts_by_shard_start(Parts const& parts, std::uint32_t count) noexcept {
    BgCtx const ctx{eff::testing::bg()};
    ::foundation::ShardedTally const calls{};
    ::fixy::HeapArray<Mark> const marks = ::fixy::with_region<Cells>(
        ::fixy::mint_heap_array(eff::testing::test().alloc, ::fixy::HeapCount<Mark>::constant<kElements>(), Mark{}),
        [&ctx, &parts, count, &calls](auto region) noexcept {
            return spawn::mint_parallel_for_n(ctx, parts, ::fixy::concurrent::WorkBudget{.read_bytes = 1 << 20},
                                              std::move(region), spawn::ShardCount{count}, spawn::reads(),
                                              [&calls](auto shard, auto spot) noexcept {
                                                  calls.add(1);
                                                  for (Mark& mark : shard) {
                                                      mark.shard = spot.index();
                                                      mark.first = spot.first();
                                                      ++mark.calls;
                                                  }
                                              });
        });
    bool is_each_in_its_shard = marks.size() == kElements;
    std::size_t index = 0;
    std::size_t shard = 0;
    for (Mark const& mark : marks) {
        while (::foundation::core::shard_start(kElements, count, shard + 1) <= index) {
            ++shard;
        }
        is_each_in_its_shard = is_each_in_its_shard && mark.shard == shard
                            && mark.first == ::foundation::core::shard_start(kElements, count, shard)
                            && mark.calls == 1;
        ++index;
    }
    std::size_t const called = Parts::coupling == spawn::BodyCoupling::WaitOnEachOther
                                 ? std::size_t{count}
                                 : ::fixy::min(std::size_t{count}, kElements);
    return is_each_in_its_shard && calls.read(eff::testing::test().nondet) == called;
}

constexpr ::fixy::FixedArray<std::uint32_t, 6> kCounts{1, 2, 3, 7, 64, 20000};

// The counts of waiting shards: at most the most threads of a loop.
constexpr ::fixy::FixedArray<std::uint32_t, 5> kWaitingCounts{1, 2, 3, 7, 16};

void test_waiting_parts_cut_by_shard_start() {
    for (std::uint32_t const count : kWaitingCounts) {
        CRUCIBLE_TEST_ASSERT(kTest, loop_cuts_by_shard_start(spawn::waiting_parts(), count));
    }
    ::fixy::check::pass(kTest, "  waiting parts cut each count of shards by shard_start\n");
}

// Runs a loop of count waiting shards over elements elements: each shard
// arrives, then spins until each shard arrived.  It ends only when each shard
// has a call and a thread of its own.
[[nodiscard]] bool run_shards_that_wait(std::uint32_t count, std::size_t elements) noexcept {
    BgCtx const ctx{eff::testing::bg()};
    ::fixy::Atomic<std::uint64_t> arrived{0};
    ::fixy::HeapArray<std::size_t> const written = ::fixy::with_region<Cells>(
        ::fixy::mint_heap_array(
            eff::testing::test().alloc,
            ::fixy::HeapCount<std::size_t>::expect_fits(elements, "the count of the test fits a layout"),
            std::size_t{0}),
        [&ctx, count, &arrived](auto region) noexcept {
            return spawn::mint_parallel_for_n(
                ctx, spawn::waiting_parts(), ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
                spawn::ShardCount{count}, spawn::reads(), [&arrived, count](auto shard, auto spot) noexcept {
                    static_cast<void>(arrived.fetch_add_acq_rel(1));
                    while (arrived.load_acquire() < count) {
                        CRUCIBLE_SPIN_PAUSE;
                    }
                    for (std::size_t& element : shard) {
                        element = spot.index() + 1;
                    }
                });
        });
    bool is_each_set = written.size() == elements;
    for (std::size_t const value : written) {
        is_each_set = is_each_set && value != 0;
    }
    return is_each_set && arrived.load_acquire() == count;
}

// Each waiting shard gets a call on a thread of its own, also a shard with no
// element, so a sibling that waits for it ends.
void test_waiting_shards_wait_on_each_other() {
    CRUCIBLE_TEST_ASSERT(kTest, run_shards_that_wait(2, 2));
    CRUCIBLE_TEST_ASSERT(kTest, run_shards_that_wait(4, 4));
    CRUCIBLE_TEST_ASSERT(kTest, run_shards_that_wait(4, 1));
    CRUCIBLE_TEST_ASSERT(kTest, run_shards_that_wait(16, 0));
    ::fixy::check::pass(kTest, "  shards that wait on each other each take a call and a thread of their own\n");
}

// A loop has at most 16 threads, and two of 17 waiting shards on one thread would
// never end.
void run_more_waiting_shards_than_threads() noexcept { static_cast<void>(run_shards_that_wait(17, 17)); }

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
    ::fixy::check::expect_dies(kTest, run_more_waiting_shards_than_threads,
                               ::fixy::TextView{"parallelism_rule_detail::kMaxFactor"});
    test_waiting_parts_cut_by_shard_start();
    test_waiting_shards_wait_on_each_other();
    test_independent_parts_cut_by_shard_start();
    ::fixy::check::pass(kTest, "test_concurrent_parallel_for_n: ALL PASSED\n");
    return 0;
}
