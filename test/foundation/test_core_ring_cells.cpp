// Tests of foundation/core/RingCells.h: a cell gives back the value that a
// store wrote, a run wraps at the end of the cells and keeps the order of its
// items, a run of signals passes, and a run longer than the cells ends the
// process.

#include <foundation/core/RingCells.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

constexpr std::size_t kCells = 8;
using Cells = ::foundation::core::RingCells<std::uint64_t, kCells>;
using CellIndex = ::foundation::core::Index<kCells>;

void test_a_cell_gives_back_its_store() {
    Cells cells{};
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(3)) == 0);
    cells.store(CellIndex::mask(3), 41);
    cells.store(CellIndex::mask(11), 42);
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(3)) == 42);
    ::foundation::core::RingCell<std::uint64_t> one{};
    CRUCIBLE_TEST_ASSERT(kTest, one.load() == 0);
    one.store(7);
    CRUCIBLE_TEST_ASSERT(kTest, one.load() == 7);
}

// A run of five items from cell 6 fills the cells 6, 7, 0, 1 and 2, and a run
// of reads from cell 6 gives the items back in their order.
void test_a_run_wraps_at_the_end() {
    Cells cells{};
    ::foundation::core::FixedArray<std::uint64_t, 5> items{};
    for (std::size_t item = 0; item < 5; ++item) {
        items.set(::foundation::core::Index<5>::check(item).expect("each item is below five"), 100 + item);
    }
    cells.store_run(CellIndex::mask(6), items.view());
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(6)) == 100 && cells.load(CellIndex::mask(7)) == 101);
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(0)) == 102 && cells.load(CellIndex::mask(2)) == 104);
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(3)) == 0);

    // The pop of a ring reads into the run of a frame, as here.
    auto const [is_read, out] = ::foundation::core::build_fixed_array<std::uint64_t, 5>([&cells](auto run) noexcept {
        cells.load_run(CellIndex::mask(6), run);
        return true;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_read);
    for (std::size_t item = 0; item < 5; ++item) {
        CRUCIBLE_TEST_ASSERT(kTest,
                             out.at(::foundation::core::Index<5>::check(item).expect("below five")) == 100 + item);
    }

    // A run that ends at the last cell takes one copy, and an empty run
    // writes nothing.
    cells.store_run(CellIndex::mask(5), items.view().prefix_up_to(3));
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(7)) == 102 && cells.load(CellIndex::mask(0)) == 102);
    cells.store_run(CellIndex::mask(0), items.view().prefix_up_to(0));
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(0)) == 102);
}

// A signal: an empty item, whose run copies no byte.
struct StartSignal final {};

// A run of signals goes into the cells and out of them, as a batch of a ring
// whose item is a signal does.
void test_a_run_of_signals_passes() {
    ::foundation::core::RingCells<StartSignal, kCells> cells{};
    ::foundation::core::FixedArray<StartSignal, 5> const signals{};
    cells.store_run(CellIndex::mask(6), signals.view());
    auto const [is_read, out] = ::foundation::core::build_fixed_array<StartSignal, 5>([&cells](auto run) noexcept {
        cells.load_run(CellIndex::mask(6), run);
        return true;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_read && out.view().size() == 5);
}

// A run of more items than the cells would write one cell two times, so it
// ends the process, for a store and for a load.
void test_a_run_past_the_cells_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            Cells cells{};
            ::foundation::core::FixedArray<std::uint64_t, kCells + 1> items{};
            cells.store_run(CellIndex::mask(0), items.view());
        },
        ::fixy::TextView{"count <= Capacity"});
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            Cells const cells{};
            auto const read =
                ::foundation::core::build_fixed_array<std::uint64_t, kCells + 1>([&cells](auto run) noexcept {
                    cells.load_run(CellIndex::mask(0), run);
                    return true;
                });
            static_cast<void>(read);
        },
        ::fixy::TextView{"count <= Capacity"});
}

}  // namespace

int main() {
    test_a_cell_gives_back_its_store();
    test_a_run_wraps_at_the_end();
    test_a_run_of_signals_passes();
    test_a_run_past_the_cells_ends_the_process();
    return 0;
}
