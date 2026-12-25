// The right twins of the fixtures whose loop element keeps a Ref of a body
// (design note 6 of fixy/concurrent/Spawn.h).
//
// Each loop refuses an element that can keep a borrow.  So the body fills the
// elements with the position of a number in a table, and the caller then makes
// the Ref of each number on its own thread, where the table outlives the Refs.
// Each of the four loops has one twin.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>

#include <cstddef>

#include "pool_host_rig.h"
#include "stored_borrow_rig.h"

namespace {

namespace rig = stored_borrow_rig;
namespace cc = ::fixy::concurrent;
namespace spawn = ::fixy::spawn;
using Position = std::size_t;

constexpr ::fixy::TestRunnerCtx kTestRunner{rig::eff::testing::test()};
constexpr std::size_t kNumbers = 4;
constexpr std::size_t kElements = 64;
// A budget past each cache, so the independent parts run on the host.
constexpr cc::WorkBudget kLargeBudget{.read_bytes = std::size_t{1} << 40U};
using Table = ::fixy::FixedArray<rig::SharedNumber, kNumbers>;
using Positions = ::fixy::HeapArray<Position>;

[[nodiscard]] Positions make_positions() noexcept {
    return ::fixy::mint_heap_array(rig::eff::testing::test().alloc, ::fixy::HeapCount<Position>::constant<kElements>(),
                                   Position{0});
}

// Makes the Ref of the number at each position on the calling thread, and gives
// the sum of the numbers through the Refs.
[[nodiscard]] int sum_through_refs(Table const& table, Positions const& positions) noexcept {
    auto const elements = ::fixy::mint_heap_array_with<rig::Element>(
        rig::eff::testing::test().alloc, ::fixy::HeapCount<rig::Element>::constant<kElements>(),
        [&table, &positions](std::size_t at) noexcept {
            Position const position = *positions.view().get(at).expect("each element has a position");
            return rig::Element{rig::core::some(rig::core::to(
                table.at(::fixy::Index<kNumbers>::check(position).expect("each position lies in the table"))))};
        });
    return rig::sum_numbers(elements);
}

// The table holds the numbers 1, 2, 3 and 4.
void fill_table(Table& table) noexcept {
    int next = 1;
    for (std::size_t at = 0; at < kNumbers; ++at) {
        table.with_element(::fixy::Index<kNumbers>::check(at).expect("each number has a place"),
                           [next](rig::SharedNumber& number) noexcept { number.value.store_release(next); });
        ++next;
    }
}

// Writes the position of the element modulo the count of the numbers.
constexpr auto kFillShard = [](auto shard, auto place) noexcept {
    std::size_t at = place.first();
    for (Position& element : shard) {
        element = at % kNumbers;
        ++at;
    }
};

void test_the_shards_of_a_loop_fill_positions() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    Table table{};
    fill_table(table);
    Positions const fixed = ::fixy::with_region<rig::Written>(make_positions(), [&ctx, &host](auto region) noexcept {
        return spawn::mint_parallel_for<8>(ctx, spawn::independent_parts(*host), kLargeBudget, std::move(region),
                                           spawn::reads(), kFillShard);
    });
    Positions const counted = ::fixy::with_region<rig::Written>(make_positions(), [&ctx, &host](auto region) noexcept {
        return spawn::mint_parallel_for_n(ctx, spawn::independent_parts(*host), kLargeBudget, std::move(region),
                                          spawn::ShardCount{8}, spawn::reads(), kFillShard);
    });
    // 64 elements hold each of the numbers 1 to 4 for 16 times.
    CRUCIBLE_FATAL_INVARIANT(sum_through_refs(table, fixed) == 160 && sum_through_refs(table, counted) == 160);
    ::fixy::check::pass(kTestRunner, "  the shards fill positions, and the caller makes the Refs\n");
}

void test_the_ranges_of_a_loop_fill_positions() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    Table table{};
    fill_table(table);
    auto const fill = [](auto part) noexcept {
        for (Position& element : part)
            element = 2;
    };
    Positions const cut = rig::core::with_mut(make_positions(), [&ctx, &host, fill](auto run) noexcept {
        CRUCIBLE_FATAL_INVARIANT(spawn::for_each_cut(ctx, spawn::independent_parts(*host), kLargeBudget,
                                                     rig::core::GrainPlan<1>{::fixy::ElementCount{kElements}},
                                                     spawn::cuts(std::move(run)), spawn::windows(), fill)
                                     .is_ok());
    });
    Positions const read = make_positions();
    auto const fill_slots = [fill](auto range) noexcept { fill(std::move(range).take_out()); };
    ::fixy::View<Position const> const run = read.view();
    Positions const slots =
        rig::core::with_mut(make_positions(), [&ctx, &host, fill_slots, run](auto written) noexcept {
            CRUCIBLE_FATAL_INVARIANT(spawn::for_each_grain_range<rig::core::GrainInputs::Run>(
                                         ctx, spawn::independent_parts(*host), kLargeBudget,
                                         rig::core::GrainPlan<1>{::fixy::ElementCount{kElements}}, run,
                                         std::move(written), spawn::cuts(), fill_slots)
                                         .is_ok());
        });
    CRUCIBLE_FATAL_INVARIANT(sum_through_refs(table, cut) == 192 && sum_through_refs(table, slots) == 192);
    ::fixy::check::pass(kTestRunner, "  the ranges fill positions, and the caller makes the Refs\n");
}

}  // namespace

int main() {
    // The rule reads the facts of this host, so the loops run on the seats.
    static_cast<void>(cc::ParallelismRule::load_host_facts(::fixy::InitLoadCtx{rig::eff::testing::init()}));
    ::fixy::check::pass(kTestRunner, "test_loop_element_twins:\n");
    test_the_shards_of_a_loop_fill_positions();
    test_the_ranges_of_a_loop_fill_positions();
    ::fixy::check::pass(kTestRunner, "test_loop_element_twins: ALL PASSED\n");
    return 0;
}
