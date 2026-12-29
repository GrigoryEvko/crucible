// Independent shards that only read a run give one result each.  The loop covers a
// region of the results with one element for each shard, and the run enters through
// reads() of fixy/concurrent/Spawn.h.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/StaticText.h>
#include <foundation/effects/Effect.h>

#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace spawn = ::fixy::spawn;

using ::fixy::HeapArray;
using ::fixy::HeapCount;
using Word = std::uint64_t;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr std::size_t kCount = 4099;
constexpr std::size_t kShards = 4;

// The tag of the region of the results.
struct Results {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

// The sum of the elements of one shard, and the position of its first element.
struct ShardSum {
    Word sum = 0;
    Word first = 0;
};

// Each shard cuts its own window of the run by shard_start.  The elements hold their
// positions, so the sum of a window has a closed form.
[[nodiscard]] bool gives_one_result_for_each_shard() noexcept {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>> const ctx{eff::testing::bg()};
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    eff::Alloc const alloc = eff::testing::test().alloc;
    HeapArray<Word> const positions = ::fixy::mint_heap_array_with<Word>(
        alloc, HeapCount<Word>::constant<kCount>(), [](std::size_t position) noexcept { return Word{position}; });
    auto const sum_window = [](auto results, auto place, auto run) noexcept {
        std::size_t const shard = place.index().raw();
        std::size_t const first = core::shard_start(run.size(), kShards, shard);
        std::size_t const end = core::shard_start(run.size(), kShards, shard + 1);
        for (ShardSum& result : results) {
            result.first = first;
            for (Word const element : run.window(first, end - first).expect("the window of a shard fits the run")) {
                result.sum += element;
            }
        }
    };
    HeapArray<ShardSum> const results = ::fixy::with_region<Results>(
        ::fixy::mint_heap_array(alloc, HeapCount<ShardSum>::constant<kShards>(), ShardSum{}),
        [&ctx, &host, &positions, sum_window](auto region) noexcept {
            // No L3 cache holds the set, so the shards take the seats of the host.
            return spawn::mint_parallel_for<kShards>(ctx, spawn::independent_parts(*host),
                                                     ::fixy::concurrent::WorkBudget{.read_bytes = std::size_t{1} << 40},
                                                     std::move(region), spawn::reads(positions), sum_window);
        });
    std::size_t shard = 0;
    for (ShardSum const& result : results) {
        Word const first = core::shard_start(kCount, kShards, shard);
        Word const count = core::shard_start(kCount, kShards, shard + 1) - first;
        if (result.first != first || result.sum != count * (2 * first + count - 1) / 2) return false;
        ++shard;
    }
    return shard == kShards;
}

// An element of a shard can hold a cell of its own beside a borrow that leads to no cell,
// such as a name of static storage.  It can own a table of such rows on the heap too.  No
// second shard reaches one of the cells.
struct Status {
    core::StaticText name{"a stage"};
    ::fixy::Atomic<std::uint32_t> state{0};
};
[[nodiscard]] HeapArray<Status> make_states() noexcept {
    return ::fixy::mint_heap_array_with<Status>(eff::testing::test().alloc, HeapCount<Status>::constant<8>(),
                                                [](std::size_t) noexcept { return Status{}; });
}
struct Table {
    Status whole;
    HeapArray<Status> rows;
};
[[nodiscard]] bool writes_the_state_of_each_named_element() noexcept {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>> const ctx{eff::testing::bg()};
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    HeapArray<Table> const tables = ::fixy::with_region<Results>(
        ::fixy::mint_heap_array_with<Table>(
            eff::testing::test().alloc, HeapCount<Table>::constant<8>(),
            [](std::size_t) noexcept { return Table{.whole = Status{}, .rows = make_states()}; }),
        [&ctx, &host](auto region) noexcept {
            return spawn::mint_parallel_for<kShards>(ctx, spawn::independent_parts(*host),
                                                     ::fixy::concurrent::WorkBudget{.read_bytes = std::size_t{1} << 40},
                                                     std::move(region), spawn::reads(), [](auto shard, auto) noexcept {
                                                         for (Table& table : shard) {
                                                             std::uint32_t at_rest = 0;
                                                             for (Status const& row : table.rows)
                                                                 at_rest += row.state.load_acquire() == 0 ? 1U : 0U;
                                                             table.whole.state.store_release(at_rest);
                                                         }
                                                     });
        });
    std::size_t counted = 0;
    for (Table const& table : tables)
        counted += table.whole.state.load_acquire();
    return counted == tables.size() * 8;
}

}  // namespace

int main() {
    CRUCIBLE_TEST_ASSERT(kTest, writes_the_state_of_each_named_element());
    CRUCIBLE_TEST_ASSERT(kTest, gives_one_result_for_each_shard());
    ::fixy::check::pass(kTest, "test_concurrent_shard_results: all tests passed\n");
    return 0;
}
