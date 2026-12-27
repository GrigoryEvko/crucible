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
    return 0;
}
