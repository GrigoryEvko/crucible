// Tests of foundation/core/StreamLines.h: a walk over the lines meets each line
// one time in a lap, a span ends at the end of its slots and tells its line, each
// door gives back the items that a store wrote, and a line shows the count that
// the producer published there.

#include <foundation/core/StreamLines.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace {

namespace core = ::foundation::core;
using core::CountPlace;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// An item of 16 bytes: three beside a count, and four in a line of their own.
struct Pair final {
    std::uint64_t number = 0;
    std::uint64_t square = 0;

    [[nodiscard]] bool operator==(Pair const&) const noexcept = default;
};

// An item of 24 bytes and an item of 40: eight of them fill a line of 192 or of 320 bytes of its
// own.  Neither count of bytes is a power of two.
struct Triple final {
    std::uint64_t number = 0;
    std::uint64_t square = 0;
    std::uint64_t cube = 0;

    [[nodiscard]] bool operator==(Triple const&) const noexcept = default;
};
struct Five final {
    std::uint64_t number = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
    std::uint64_t fourth = 0;
    std::uint64_t square = 0;

    [[nodiscard]] bool operator==(Five const&) const noexcept = default;
};

[[nodiscard]] std::uint64_t number_of(std::uint64_t item) noexcept { return item; }
[[nodiscard]] std::uint64_t number_of(Pair const& item) noexcept { return item.number; }
[[nodiscard]] std::uint64_t number_of(Triple const& item) noexcept { return item.number; }
[[nodiscard]] std::uint64_t number_of(Five const& item) noexcept { return item.number; }
template <class T>
[[nodiscard]] T item_of(std::uint64_t number) noexcept {
    if constexpr (std::is_same_v<T, Pair>) {
        return Pair{.number = number, .square = number * number};
    } else if constexpr (std::is_same_v<T, Triple>) {
        return Triple{.number = number, .square = number * number, .cube = number * number * number};
    } else if constexpr (std::is_same_v<T, Five>) {
        return Five{.number = number,
                    .second = number + 2,
                    .third = number + 3,
                    .fourth = number + 4,
                    .square = number * number};
    } else {
        return T{number};
    }
}

constexpr std::size_t kLines = 5;

// The walk from the line of the first item: each line one time, and then the
// first line again.  after(steps) gives the line of the same count of steps.
template <class Lines>
void test_a_walk_meets_each_line_one_time() {
    typename Lines::LinePlace const first = Lines::line_of(0);
    typename Lines::LinePlace line = first;
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        CRUCIBLE_TEST_ASSERT(kTest, line == Lines::line_of(steps * Lines::line_items));
        CRUCIBLE_TEST_ASSERT(kTest, line == Lines::line_of((steps + kLines) * Lines::line_items + 1));
        CRUCIBLE_TEST_ASSERT(kTest, line == first.after(steps));
        CRUCIBLE_TEST_ASSERT(kTest, (line == first) == (steps == 0));
        line = line.next();
    }
    CRUCIBLE_TEST_ASSERT(kTest, line == first);
    // A mark for each second line, and for the first line of each lap.
    CRUCIBLE_TEST_ASSERT(kTest, first.template is_each<2>());
    CRUCIBLE_TEST_ASSERT(kTest, first.next().template is_each<2>() != first.after(2).template is_each<2>());
}

// A span over the slots of one line.  Its line and its slot stay right at each
// step, also when the span is done.  A done span gives no cell and stays as it is, because the
// bytes after its slots can be the count of the line.
template <class Lines>
void test_a_span_tells_its_line_and_its_slot() {
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        typename Lines::LinePlace const line = Lines::line_of(steps * Lines::line_items);
        for (std::uint64_t end = 1; end <= Lines::line_items; ++end) {
            for (std::uint64_t first = 0; first <= end; ++first) {
                typename Lines::Span span = Lines::Span::over(line, first, end);
                for (std::uint64_t slot = first; slot <= end; ++slot) {
                    CRUCIBLE_TEST_ASSERT(kTest, span.line() == line && span.slot() == slot);
                    CRUCIBLE_TEST_ASSERT(kTest, span.is_done() == (slot == end));
                    CRUCIBLE_TEST_ASSERT(kTest, span.take_cell().is_some() == (slot != end));
                }
                CRUCIBLE_TEST_ASSERT(kTest, span.take_cell().is_none());
                CRUCIBLE_TEST_ASSERT(kTest, span.is_done() && span.line() == line && span.slot() == end);
            }
        }
    }
}

// Each door writes and reads the items of its own cells.  The items carry their
// position, so an item in a wrong cell is a wrong number.
template <class T, class Lines>
void test_each_door_reads_what_a_store_wrote() {
    Lines lines{};
    std::uint64_t number = 100;
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        typename Lines::LinePlace const line = Lines::line_of(steps * Lines::line_items);
        ::fixy::FixedArray<T, Lines::line_items> items{};
        for (auto const slot : items.indices())
            items.set(slot, item_of<T>(number + slot.raw()));
        if (steps % 3 == 0) {
            lines.store_line(line, items.view());
        } else if (steps % 3 == 1) {
            // A part of one item from the first slot, and the rest after it.
            lines.store_part(line, ::fixy::index<0>(), items.view().prefix_up_to(1));
            for (auto const second : Lines::SlotIndex::check(1))
                lines.store_part(line, second, items.view().suffix_after(1));
        } else {
            typename Lines::Span span = Lines::Span::over(line, 0, Lines::line_items);
            for (T const& item : items.view()) {
                for (auto const cell : span.take_cell())
                    lines.store_item(cell, item);
            }
        }
        number += Lines::line_items;
    }

    number = 100;
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        typename Lines::LinePlace const line = Lines::line_of(steps * Lines::line_items);
        auto const [is_read, whole] = core::build_fixed_array<T, Lines::line_items>([&lines, line](auto out) noexcept {
            lines.load_line(line, out);
            return true;
        });
        CRUCIBLE_TEST_ASSERT(kTest, is_read);
        std::uint64_t lent = 0;
        lines.lend_line(line, [&lent, number](::fixy::View<T const> run) noexcept {
            for (T const& item : run) {
                if (number_of(item) == number + lent) ++lent;
            }
        });
        CRUCIBLE_TEST_ASSERT(kTest, lent == Lines::line_items);
        std::uint64_t loaded = 0;
        for (typename Lines::Span span = Lines::Span::over(line, 0, Lines::line_items); !span.is_done(); ++loaded) {
            for (auto const cell : span.take_cell())
                CRUCIBLE_TEST_ASSERT(kTest, number_of(lines.load_item(cell)) == number + loaded);
        }
        CRUCIBLE_TEST_ASSERT(kTest, loaded == Lines::line_items);
        for (auto const slot : whole.indices())
            CRUCIBLE_TEST_ASSERT(kTest, number_of(whole.at(slot)) == number + slot.raw());
        number += Lines::line_items;
    }
}

// The three ways to name the line that comes steps lines after the first one.
enum class Way : std::uint8_t {
    by_count,
    by_next,
    by_after
};
template <class Lines>
[[nodiscard]] typename Lines::LinePlace line_at(Way way, std::size_t steps) {
    typename Lines::LinePlace line = Lines::line_of(0);
    if (way == Way::by_count) return Lines::line_of(steps * Lines::line_items);
    if (way == Way::by_after) return line.after(steps);
    for (std::size_t step = 0; step < steps; ++step)
        line = line.next();
    return line;
}

// The doors of one item reach a cell through the bytes of the lines, and the doors of a line go
// through the line.  Both must meet in the same cells of the same line, for each way to name it.
// The test writes each line before it reads one, so two lines with a common byte show too.  Each
// field of an item depends on its number, so a shifted item is a wrong item.  No item touches a
// published count.
template <class T, class Lines, CountPlace Where>
void test_an_item_and_its_line_meet_in_the_same_cells() {
    for (Way const written : {Way::by_count, Way::by_next, Way::by_after}) {
        for (Way const read : {Way::by_count, Way::by_next, Way::by_after}) {
            Lines lines{};
            auto const number_at = [](std::size_t steps, std::uint64_t slot) noexcept {
                return 1000 + steps * Lines::line_items + slot;
            };
            for (std::size_t steps = 0; steps < kLines; ++steps)
                lines.publish(line_at<Lines>(written, steps), 7 + steps);
            // Each item by itself, and then each line as a whole.
            for (std::size_t steps = 0; steps < kLines; ++steps) {
                typename Lines::Span span = Lines::Span::over(line_at<Lines>(written, steps), 0, Lines::line_items);
                for (std::uint64_t slot = 0; slot < Lines::line_items; ++slot) {
                    for (auto const cell : span.take_cell())
                        lines.store_item(cell, item_of<T>(number_at(steps, slot)));
                }
            }
            for (std::size_t steps = 0; steps < kLines; ++steps) {
                std::uint64_t slot = 0;
                bool is_right = true;
                lines.lend_line(line_at<Lines>(read, steps), [&](::fixy::View<T const> run) noexcept {
                    for (T const& item : run)
                        is_right = is_right && item == item_of<T>(number_at(steps, slot++));
                });
                CRUCIBLE_TEST_ASSERT(kTest, is_right && slot == Lines::line_items);
            }
            // Each line as a whole, in the opposite order of numbers, and then each item by itself.
            for (std::size_t steps = 0; steps < kLines; ++steps) {
                ::fixy::FixedArray<T, Lines::line_items> items{};
                for (auto const slot : items.indices())
                    items.set(slot, item_of<T>(number_at(kLines - 1 - steps, slot.raw())));
                lines.store_line(line_at<Lines>(written, steps), items.view());
            }
            for (std::size_t steps = 0; steps < kLines; ++steps) {
                typename Lines::Span span = Lines::Span::over(line_at<Lines>(read, steps), 0, Lines::line_items);
                for (std::uint64_t slot = 0; slot < Lines::line_items; ++slot) {
                    T const wanted = item_of<T>(number_at(kLines - 1 - steps, slot));
                    ::fixy::Option<typename Lines::CellPlace> const taken = span.take_cell();
                    CRUCIBLE_TEST_ASSERT(kTest, taken.is_some());
                    for (auto const cell : taken)
                        CRUCIBLE_TEST_ASSERT(kTest, lines.load_item(cell) == wanted);
                }
                CRUCIBLE_TEST_ASSERT(kTest, lines.published_count(line_at<Lines>(read, steps))
                                                == 7 + (Where == CountPlace::in_the_line ? steps : kLines - 1));
            }
        }
    }
}

// Whether a counted span knows the room of the ring, or its first step looks at it.
enum class Room : std::uint8_t {
    unknown,
    known,
};

// Takes each of free slots by the steps of a counted span, which stands behind count items and
// before slot of line.  It meets the cells that a plain span over the same slots meets, and it
// tells its line, its slot and its count before each step and after the last one.  It asks for a
// look at the room at the end of a line, and before each slot of a line that is short.
template <class T, class Lines>
void expect_the_steps(Lines& lines, typename Lines::CountedSpan counted, typename Lines::LinePlace line,
                      std::uint64_t slot, std::uint64_t free, std::uint64_t count, Room room) {
    for (;; --free, ++slot, ++count) {
        CRUCIBLE_TEST_ASSERT(kTest, counted.count() == count);
        CRUCIBLE_TEST_ASSERT(kTest, counted.line() == line && counted.slot() == slot);
        bool const is_short = slot + free < Lines::line_items;
        CRUCIBLE_TEST_ASSERT(kTest,
                             counted.is_done() == (slot == Lines::line_items || is_short || room == Room::unknown));
        if (free == 0) return;
        if (slot == Lines::line_items) {
            line = line.next();
            slot = 0;
        }
        // The number goes in by the cell of the counted span, and it comes back by the cell of the
        // plain one.  A span that needs a look gives no cell and no line, also when its line is short.
        bool const is_look_due = counted.is_done();
        std::uint64_t written = 0;
        for (auto const [cell, line_of_cell] : counted.take_cell()) {
            CRUCIBLE_TEST_ASSERT(kTest, line_of_cell == line);
            lines.store_item(cell, item_of<T>(100 + slot));
            ++written;
        }
        CRUCIBLE_TEST_ASSERT(kTest, written == (is_look_due ? 0U : 1U));
        if (is_look_due) lines.store_item(counted.take_cell_after_a_look(free), item_of<T>(100 + slot));
        room = Room::known;
        for (auto const cell : Lines::Span::over(line, slot, slot + 1).take_cell()) {
            CRUCIBLE_TEST_ASSERT(kTest, number_of(lines.load_item(cell)) == 100 + slot);
            lines.store_item(cell, item_of<T>(0));
        }
    }
}

// A counted span that opens before each slot of each line, behind start items, goes on into the
// room that the ring has: through the rest of its line, and into the next two lines.
template <class T, class Lines>
void test_a_counted_span_goes_on_into_the_room(std::uint64_t start) {
    Lines lines{};
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        typename Lines::LinePlace const line = Lines::line_of(steps * Lines::line_items);
        for (std::uint64_t slot = 1; slot <= Lines::line_items; ++slot) {
            for (std::uint64_t free = 0; free <= 2 * Lines::line_items + 1; ++free) {
                expect_the_steps<T>(lines, Lines::CountedSpan::behind(line, slot, start), line, slot, free, start,
                                    Room::unknown);
            }
        }
    }
}

// A batch wrote items with no step.  The span goes behind them, and it takes the rest of the line
// when the ring has room for it.  The copy that it came from stays where it was.
template <class T, class Lines>
void test_a_counted_span_goes_behind_a_batch(std::uint64_t start) {
    Lines lines{};
    typename Lines::LinePlace const from = Lines::line_of(0);
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        typename Lines::LinePlace const line = Lines::line_of(steps * Lines::line_items);
        for (std::uint64_t slot = 1; slot <= Lines::line_items; ++slot) {
            for (std::uint64_t free = 0; free <= Lines::line_items + 1; ++free) {
                std::uint64_t const items = 1 + steps * Lines::line_items + slot;
                typename Lines::CountedSpan const own = Lines::CountedSpan::behind(from, 1, start);
                typename Lines::CountedSpan working = own;
                working.go_behind(line, slot, items, free);
                expect_the_steps<T>(lines, working, line, slot, free, start + items, Room::known);
                expect_the_steps<T>(lines, own, from, 1, 0, start, Room::unknown);
            }
        }
    }
}

// A slot outside a line, a start at the limit of the count, and a step after a look that a span does
// not need or that found no room each end the process.
void test_a_counted_span_refuses_wrong_numbers() {
    using Lines = core::StreamLines<std::uint64_t, kLines, CountPlace::in_the_line>;
    using Counted = Lines::CountedSpan;
    ::fixy::check::expect_dies(
        kTest, [] noexcept { static_cast<void>(Counted::behind(Lines::line_of(0), Lines::line_items + 1, 40)); },
        ::fixy::TextView{"slot <= line_items"});
    ::fixy::check::expect_dies(
        kTest, [] noexcept { static_cast<void>(Counted::behind(Lines::line_of(0), 0, 40)); },
        ::fixy::TextView{"slot >= 1"});
    ::fixy::check::expect_dies(
        kTest, [] noexcept { static_cast<void>(Counted::behind(Lines::line_of(0), 1, Counted::start_limit)); },
        ::fixy::TextView{"count < start_limit"});
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            Counted span = Counted::behind(Lines::line_of(0), 1, 40);
            static_cast<void>(span.take_cell_after_a_look(Lines::line_items));
            static_cast<void>(span.take_cell_after_a_look(Lines::line_items));
        },
        ::fixy::TextView{"is_done()"});
    ::fixy::check::expect_dies(
        kTest, [] noexcept { static_cast<void>(Counted::behind(Lines::line_of(0), 1, 40).take_cell_after_a_look(0)); },
        ::fixy::TextView{"free >= 1"});
}

// The doors that take the cache lines of a line change no item and no count.
template <class T, class Lines, CountPlace Where>
void test_the_takes_change_no_item() {
    Lines lines{};
    auto const number_at = [](std::size_t steps, std::uint64_t slot) noexcept {
        return 300 + steps * Lines::line_items + slot;
    };
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        typename Lines::LinePlace const line = Lines::line_of(steps * Lines::line_items);
        ::fixy::FixedArray<T, Lines::line_items> items{};
        for (auto const slot : items.indices())
            items.set(slot, item_of<T>(number_at(steps, slot.raw())));
        lines.store_line(line, items.view());
        lines.publish(line, 9 + steps);
    }
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        typename Lines::LinePlace const line = Lines::line_of(steps * Lines::line_items);
        lines.own_line(line);
        for (std::uint64_t first = 0; first < Lines::line_items; ++first) {
            for (auto const slot : Lines::SlotIndex::check(first))
                lines.own_from(line, slot);
        }
    }
    for (std::size_t steps = 0; steps < kLines; ++steps) {
        typename Lines::LinePlace const line = Lines::line_of(steps * Lines::line_items);
        std::uint64_t slot = 0;
        for (typename Lines::Span span = Lines::Span::over(line, 0, Lines::line_items); !span.is_done(); ++slot) {
            for (auto const cell : span.take_cell())
                CRUCIBLE_TEST_ASSERT(kTest, lines.load_item(cell) == item_of<T>(number_at(steps, slot)));
        }
        CRUCIBLE_TEST_ASSERT(kTest, lines.published_count(line)
                                        == (Where == CountPlace::in_the_line ? 9 + steps : 8 + kLines));
    }
}

// A count in the line belongs to that line, and a count in its own line to all.
template <class Lines, CountPlace Where>
void test_a_line_shows_the_published_count() {
    Lines lines{};
    typename Lines::LinePlace const first = Lines::line_of(0);
    typename Lines::LinePlace const second = first.next();
    CRUCIBLE_TEST_ASSERT(kTest, lines.published_count(first) == 0 && lines.published_count(second) == 0);
    for (auto const cell : Lines::Span::over(first, 0, 1).take_cell())
        lines.publish(cell, 1);
    CRUCIBLE_TEST_ASSERT(kTest, lines.published_count(first) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, lines.published_count(second) == (Where == CountPlace::in_the_line ? 0 : 1));
    lines.publish(second, Lines::line_items + 2);
    CRUCIBLE_TEST_ASSERT(kTest, lines.published_count(second) == Lines::line_items + 2);
    CRUCIBLE_TEST_ASSERT(kTest, lines.published_count(first)
                                    == (Where == CountPlace::in_the_line ? 1 : Lines::line_items + 2));
}

template <class T, CountPlace Where>
void test_lines() {
    using Lines = core::StreamLines<T, kLines, Where>;
    test_a_walk_meets_each_line_one_time<Lines>();
    test_a_span_tells_its_line_and_its_slot<Lines>();
    if constexpr (Where == CountPlace::in_the_line) {
        auto const test_from = [](std::uint64_t start) {
            test_a_counted_span_goes_on_into_the_room<T, Lines>(start);
            test_a_counted_span_goes_behind_a_batch<T, Lines>(start);
        };
        // The count of the first items is less than the place of a cell, so the base wraps there.
        test_from(0);
        test_from(Lines::line_items);
        test_from((std::uint64_t{1} << 32) - 2);
        test_from(Lines::CountedSpan::start_limit - 1);
    }
    test_each_door_reads_what_a_store_wrote<T, Lines>();
    test_an_item_and_its_line_meet_in_the_same_cells<T, Lines, Where>();
    test_a_line_shows_the_published_count<Lines, Where>();
    test_the_takes_change_no_item<T, Lines, Where>();
}

}  // namespace

int main() {
    test_lines<std::uint64_t, CountPlace::in_the_line>();
    test_lines<std::uint64_t, CountPlace::in_its_own_line>();
    test_lines<Pair, CountPlace::in_the_line>();
    test_lines<Pair, CountPlace::in_its_own_line>();
    test_lines<Triple, CountPlace::in_its_own_line>();
    test_lines<Five, CountPlace::in_its_own_line>();
    test_a_counted_span_refuses_wrong_numbers();
    return 0;
}
