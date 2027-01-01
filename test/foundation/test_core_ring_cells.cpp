// Tests of foundation/core/RingCells.h: a cell gives back the value that a
// store wrote, a run wraps at the end of the cells and keeps the order of its
// items, a run of signals passes, each door takes each kind of item of
// ring_items.h, and a run longer than the cells ends the process.

#include <foundation/core/RingCells.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/OwnedThread.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include "ring_items.h"

#include <cstddef>
#include <cstdint>
#include <utility>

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

// A load of each count gives the items of its cells and writes no byte after them.  The
// counts cover the short copy, the copy of memcpy and the wrap.
void test_a_load_of_each_count_ends_after_its_items() {
    constexpr std::size_t kMany = 64;
    using ManyIndex = ::foundation::core::Index<kMany>;
    ::foundation::core::RingCells<std::uint64_t, kMany> cells{};
    for (std::size_t cell = 0; cell < kMany; ++cell)
        cells.store(ManyIndex::mask(cell), 1000 + cell);
    for (std::size_t first = 0; first < kMany; first += 7) {
        for (std::size_t count = 0; count <= kMany; ++count) {
            auto const [is_read, out] = ::foundation::core::build_fixed_array<std::uint64_t, kMany + 1>(
                [&cells, first, count](auto run) noexcept {
                    cells.load_run(ManyIndex::mask(first),
                                   ::foundation::core::take_prefix_up_to(std::move(run), count));
                    return true;
                });
            CRUCIBLE_TEST_ASSERT(kTest, is_read);
            std::size_t place = 0;
            for (std::uint64_t const item : out.view()) {
                CRUCIBLE_TEST_ASSERT(kTest, item == (place < count ? 1000 + (first + place) % kMany : 0));
                ++place;
            }
        }
    }
}

// The three doors of all cells, whose View holds the count in its type.
void test_the_doors_of_all_cells() {
    Cells cells{};
    ::foundation::core::FixedArray<std::uint64_t, kCells> items{};
    for (auto const at : items.indices())
        items.set(at, 500 + at.raw());
    cells.store_all(items.view());
    for (auto const at : items.indices())
        CRUCIBLE_TEST_ASSERT(kTest, cells.load(at) == 500 + at.raw());
    auto const [is_read, out] =
        ::foundation::core::build_fixed_array<std::uint64_t, kCells>([&cells](auto run) noexcept {
            cells.load_all(run);
            return true;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_read && out == items);
    std::uint64_t next = 500;
    cells.lend_all([&next](::foundation::core::View<std::uint64_t const> run) noexcept {
        for (std::uint64_t const item : run) {
            if (item == next) ++next;
        }
    });
    CRUCIBLE_TEST_ASSERT(kTest, next == 500 + kCells);
}

// A run that does not wrap goes into each run of cells, and the other cells stay.
void test_a_run_to_the_end() {
    ::foundation::core::FixedArray<std::uint64_t, kCells> items{};
    for (auto const at : items.indices())
        items.set(at, 700 + at.raw());
    for (std::uint64_t first = 0; first < kCells; ++first) {
        for (std::uint64_t count = 0; count <= kCells - first; ++count) {
            Cells cells{};
            cells.store_run_to_end(CellIndex::mask(first), items.view().prefix_up_to(count));
            for (std::uint64_t cell = 0; cell < kCells; ++cell) {
                bool const is_stored = cell >= first && cell < first + count;
                CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(cell)) == (is_stored ? 700 + cell - first : 0));
            }
        }
    }
}

// A run of made values goes into each run of cells, and the other cells stay.
void test_a_run_of_made_values() {
    for (std::uint64_t first = 0; first < kCells; ++first) {
        for (std::uint64_t count = 0; count <= kCells - first; ++count) {
            Cells cells{};
            std::uint64_t calls = 0;
            cells.store_each(CellIndex::mask(first), count, [&calls](std::size_t position) noexcept {
                ++calls;
                return std::uint64_t{900 + position};
            });
            CRUCIBLE_TEST_ASSERT(kTest, calls == count);
            for (std::uint64_t cell = 0; cell < kCells; ++cell) {
                bool const is_made = cell >= first && cell < first + count;
                CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(cell)) == (is_made ? 900 + cell - first : 0));
            }
        }
    }
}

// The door that takes the cache lines of the cells changes no cell.
void test_a_take_changes_no_cell() {
    Cells cells{};
    for (std::uint64_t cell = 0; cell < kCells; ++cell)
        cells.store(CellIndex::mask(cell), 700 + cell);
    for (std::uint64_t first = 0; first < kCells; ++first) {
        cells.own_from(CellIndex::mask(first));
        // The last counts go past the end of the cells, and the door stops there.
        for (std::uint64_t count = 0; count <= kCells + 1; ++count)
            cells.own_run(CellIndex::mask(first), count);
    }
    for (std::uint64_t cell = 0; cell < kCells; ++cell)
        CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(cell)) == 700 + cell);
}

// Two threads share one cache line of cells.  One writes the first cells again and again, as
// a producer does with the cells that a tail gave back.  The other one calls take on cells that
// lie outside of them.  A take that wrote one of the first cells would bring an old number back
// there.
template <std::uint64_t First, class Take>
void race_a_take(Take const& take) {
    constexpr std::uint64_t kTurns = 20000;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Cells cells{};
    bool is_right = true;
    auto writer = [&cells, &is_right](auto const& /*bg*/) noexcept {
        for (std::uint64_t turn = 1; turn <= kTurns; ++turn) {
            for (std::uint64_t cell = First; cell < First + 4; ++cell) {
                is_right = is_right && cells.load(CellIndex::mask(cell)) == (turn - 1) * (cell + 1);
                cells.store(CellIndex::mask(cell), turn * (cell + 1));
            }
        }
    };
    auto taker = [&cells, &take](auto const& /*bg*/) noexcept {
        for (std::uint64_t turn = 1; turn <= kTurns; ++turn)
            take(cells);
    };
    ::fixy::thread::run_joined_raw_probe(ctx, kTest, "the bare cells are the state under test",
                                         ::fixy::thread::ThreadOptions{}, std::move(writer), std::move(taker))
        .expect("the thread door starts the writer and the taker");
    CRUCIBLE_TEST_ASSERT(kTest, is_right);
    for (std::uint64_t cell = First; cell < First + 4; ++cell)
        CRUCIBLE_TEST_ASSERT(kTest, cells.load(CellIndex::mask(cell)) == kTurns * (cell + 1));
}
void test_a_take_leaves_the_other_cells() {
    race_a_take<0>([](Cells& cells) noexcept { cells.own_from(CellIndex::mask(4)); });
    race_a_take<4>([](Cells& cells) noexcept { cells.own_run(CellIndex::mask(0), 4); });
}

// A signal: an empty item, whose run copies no byte.
struct StartSignal final {};

// A run of signals goes into the cells and out of them, as a batch of a ring
// whose item is a signal does.
void test_a_run_of_signals_passes() {
    ::foundation::core::RingCells<StartSignal, kCells> cells{};
    ::foundation::core::FixedArray<StartSignal, 5> const signals{};
    cells.store_run(CellIndex::mask(6), signals.view());
    cells.store_run_to_end(CellIndex::mask(3), signals.view());
    auto const [is_read, out] = ::foundation::core::build_fixed_array<StartSignal, 5>([&cells](auto run) noexcept {
        cells.load_run(CellIndex::mask(6), run);
        return true;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_read && out.view().size() == 5);
}

// Stores Count items of a kind from cell first on, and reads them back in a run and in
// place.
template <class Kind, std::size_t Count, class KindCells>
void test_a_run_of_a_kind(KindCells& cells, std::uint64_t first, std::uint64_t number) {
    using Item = typename Kind::Item;
    using Place = ::foundation::core::Index<32>;
    auto const items = foundation_test::make_items<Kind, Count>(number);
    auto const is_read_back = [&cells, first](std::uint64_t from) noexcept {
        auto const [is_read, out] =
            ::foundation::core::build_fixed_array<Item, Count>([&cells, first](auto run) noexcept {
                cells.load_run(Place::mask(first), run);
                return true;
            });
        return is_read && foundation_test::are_made_from<Kind>(out.view(), from);
    };
    if (first + Count <= 32) {
        auto const earlier = foundation_test::make_items<Kind, Count>(number + 50);
        cells.store_run_to_end(Place::mask(first), earlier.view());
        CRUCIBLE_TEST_ASSERT(kTest, is_read_back(number + 50));
    }
    cells.store_run(Place::mask(first), items.view());
    CRUCIBLE_TEST_ASSERT(kTest, is_read_back(number));
    if constexpr (::foundation::core::RingLendValue<Item>) {
        std::size_t lent = 0;
        while (lent < Count) {
            std::uint64_t const from = number + lent;
            bool is_same = false;
            std::size_t const count =
                cells.lend_run(Place::mask(first + lent), Count - lent, [from, &is_same](auto view) noexcept {
                    is_same = foundation_test::are_made_from<Kind>(view, from);
                });
            CRUCIBLE_TEST_ASSERT(kTest, count != 0 && is_same);
            lent += count;
        }
    }
}

// Each door of the cells takes each kind of item: one cell, a short run, a long run, and a
// run that wraps.
template <class Kind>
void test_the_doors_take_a_kind() {
    ::foundation::core::RingCells<typename Kind::Item, 32> cells{};
    cells.store(::foundation::core::Index<32>::mask(3), Kind::make(7));
    CRUCIBLE_TEST_ASSERT(kTest, cells.load(::foundation::core::Index<32>::mask(3)) == Kind::make(7));
    ::foundation::core::RingCell<typename Kind::Item> one{};
    one.store(Kind::make(8));
    CRUCIBLE_TEST_ASSERT(kTest, one.load() == Kind::make(8));
    test_a_run_of_a_kind<Kind, 5>(cells, 2, 100);
    test_a_run_of_a_kind<Kind, 20>(cells, 4, 200);
    test_a_run_of_a_kind<Kind, 5>(cells, 30, 300);
    test_a_run_of_a_kind<Kind, 20>(cells, 25, 400);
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
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            Cells cells{};
            cells.store_each(CellIndex::mask(1), kCells,
                             [](std::size_t position) noexcept -> std::uint64_t { return position; });
        },
        ::fixy::TextView{"count <= room_to_end_(first)"});
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            Cells cells{};
            ::foundation::core::FixedArray<std::uint64_t, kCells> items{};
            cells.store_run_to_end(CellIndex::mask(1), items.view());
        },
        ::fixy::TextView{"count <= room_to_end_(first)"});
}

}  // namespace

int main() {
    test_a_cell_gives_back_its_store();
    test_a_run_wraps_at_the_end();
    test_a_load_of_each_count_ends_after_its_items();
    test_the_doors_of_all_cells();
    test_a_run_to_the_end();
    test_a_run_of_made_values();
    test_a_take_changes_no_cell();
    test_a_take_leaves_the_other_cells();
    test_a_run_of_signals_passes();
    foundation_test::for_each_ring_item([]<class Kind>() { test_the_doors_take_a_kind<Kind>(); });
    test_a_run_past_the_cells_ends_the_process();
    return 0;
}
