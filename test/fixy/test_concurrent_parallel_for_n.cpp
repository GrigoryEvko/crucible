// Tests of mint_parallel_for_n of fixy/concurrent/Spawn.h: a loop over a
// region cut into a count of shards at run time.
//
// Each shard adds one more than its index to each of its elements, so the
// region after the loop names the shard of each element.  Each count of
// shards, from one to more shards than elements, gives the cut of
// shard_start: each element in one shard, the first of each shard at its
// ShardSpot, and no call for a shard of no element.  The loop runs on waiting
// parts of 1, 2 and 4 ranges, and on independent parts of a host, with the
// count of the parallelism rule and with a stated count of 8 ranges.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/core/Arithmetic.h>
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
        ::fixy::mint_heap_array(eff::testing::test().alloc, ::fixy::ElementCount{kElements}, std::size_t{0}),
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

void test_waiting_parts_cut_by_shard_start() {
    for (std::uint32_t const ranges : ::fixy::FixedArray<std::uint32_t, 3>{1, 2, 4}) {
        for (std::uint32_t const count : kCounts) {
            CRUCIBLE_TEST_ASSERT(
                kTest, loop_cuts_by_shard_start(spawn::waiting_parts(::fixy::concurrent::RangeCount{ranges}), count));
        }
    }
    ::fixy::check::pass(kTest, "  waiting parts of 1, 2 and 4 ranges cut each count of shards by shard_start\n");
}

void test_independent_parts_cut_by_shard_start() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    for (std::uint32_t const count : kCounts) {
        CRUCIBLE_TEST_ASSERT(kTest, loop_cuts_by_shard_start(spawn::independent_parts(*host), count));
        CRUCIBLE_TEST_ASSERT(
            kTest, loop_cuts_by_shard_start(
                       spawn::independent_parts_of_ranges(kTest, *host, ::fixy::concurrent::RangeCount{8}), count));
    }
    ::fixy::check::pass(kTest, "  independent parts of a host cut each count of shards by shard_start\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_concurrent_parallel_for_n:\n");
    test_waiting_parts_cut_by_shard_start();
    test_independent_parts_cut_by_shard_start();
    ::fixy::check::pass(kTest, "test_concurrent_parallel_for_n: ALL PASSED\n");
    return 0;
}
