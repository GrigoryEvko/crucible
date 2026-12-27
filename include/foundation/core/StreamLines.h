#pragma once

// The cells of a ring of one producer and one consumer, line by line, with the
// count of the items that the producer published.
//
//   lines.store_item(cell, item)          writes one item
//   lines.store_part(line, slot, items)   writes some items of one line
//   lines.store_line(line, items)         writes each item of one line
//   lines.load_item(cell)                 reads one item
//   lines.load_part(line, slot, out)      reads some items of one line
//   lines.load_line(line, out)            reads each item of one line
//   lines.lend_part(line, slot, count, body)
//   lines.lend_line(line, body)           lends items of one line in place
//   lines.publish(cell, count)            publishes the count of the items
//   lines.published_count(line)           reads the published count
//   lines.prefetch(line)                  asks the cache for a line
//   lines.own_line(line)                  takes the cache lines of a line that the caller read
//   lines.own_from(line, slot)            takes those of its items from one slot on
//
// Count
//   The producer publishes how many items it pushed in all.  CountPlace says
//   where that count lives.  With in_the_line, the last 8 bytes of each line hold
//   the count after the last item of this line, so one line carries the items and
//   their count to the other core.  With in_its_own_line, one count serves all
//   lines, and it stands in a line of its own.  Small items leave room for the
//   count, and larger items fill a line better alone.
//
// Order of the lines
//   The next line of the ring lies at the address before.  On an EPYC 9754, a
//   stream over 74 to 293 lines in that order took 0.40 to 0.62 of the time of a
//   stream over lines in a row.  The likely cause, which no measure proves: a store
//   makes a prefetcher of the producer fetch the line after it as a shared copy.
//   With lines in a row, that is the next line to write, and its store then needs a
//   second trip to own the line.  In this order it is the line that the producer
//   wrote last.  The counters agree: a line took 0.02 changes from shared to
//   exclusive in this order, 0.21 in a row and 0.89 in a random order.  The order
//   has no measure on a core other than Zen 4.
//
// Count of the lines
//   On the same EPYC 9754, a stream of whole lines took 3.7 to 4.5 ns for a line in a
//   ring of up to 256 lines (16 KB), and 10 to 13 ns from 384 lines on.  The likely
//   cause, which no measure proves, is the same shared copy: a line took 1.00 changes
//   to exclusive with 1024 lines and 0.01 with 148.  So give a stream of batches a
//   capacity of at most 256 lines, when that holds a burst of the producer.
//
// Places
//   A LinePlace is the place of a line, and a CellPlace is the place of an item,
//   both as a count of bytes from the first line in memory.  So the next item of
//   a line is one add away, and an access is one load or one store.  Only the
//   lines make a place.
//
// Order of the accesses
//   The protocol of the ring orders each access of a cell.  publish is a release
//   store and published_count is an acquire load, so a reader that sees a count
//   sees each item before it.  The producer publishes its lines in order, so a
//   count in one line also shows that each line before it is full.
//
// The protocol hands each value of a cell from one thread to another, so the
// class states handoff_cell{} of foundation/Transfer.h, as RingCells does.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/FreshCopy.h>
#include <foundation/core/Index.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

// Where the count of the published items lives (the count).
enum class CountPlace : std::uint8_t {
    in_the_line = 0,
    in_its_own_line = 1,
};

namespace detail {

// The bytes of one line of the cache.
inline constexpr std::size_t stream_line_bytes = 64;

[[nodiscard]] consteval std::size_t greatest_common_divisor_(std::size_t larger, std::size_t smaller) {
    return smaller == 0 ? larger : greatest_common_divisor_(smaller, larger % smaller);
}

// The items of one line.  A line with its count holds the items that fit beside
// it.  A line without a count is the fewest lines of the cache that whole items
// fill: 8 items of 24 bytes fill three.
template <class T, CountPlace Where>
[[nodiscard]] consteval std::size_t stream_line_items_() {
    if constexpr (Where == CountPlace::in_the_line) {
        return (stream_line_bytes - sizeof(std::uint64_t)) / sizeof(T);
    } else {
        return stream_line_bytes / greatest_common_divisor_(stream_line_bytes, sizeof(T));
    }
}

}  // namespace detail

// The items of one line of StreamLines.
template <class T, CountPlace Where>
inline constexpr std::size_t stream_line_items = detail::stream_line_items_<T, Where>();

// A cell value of which at least one fits into a line beside its count.  A
// signal, an empty item, has no byte to order, so it is no value of a line.  Neither is
// a value with the tag of a sum, such as an Option: the lines reach their cells through
// bytes, and only a constructor of the sum writes that tag (holds_sum_tag_v of
// foundation/core/CopyElement.h).
template <class T, CountPlace Where>
concept StreamLineValue =
    RingCellValue<T> && !detail::SignalElement<T> && !detail::holds_sum_tag_v<T> && stream_line_items<T, Where> != 0;

namespace detail {

// One line with its count: its items, the bytes that no item takes, and the
// count after its last item.
template <class T>
struct alignas(stream_line_bytes) LineWithCount {
    static constexpr std::size_t items = stream_line_items<T, CountPlace::in_the_line>;
    static constexpr std::size_t spare = stream_line_bytes - sizeof(std::uint64_t) - items * sizeof(T);

    RingCells<T, items> cells{};
    FixedArray<std::uint8_t, spare> const pad{};
    Atomic<std::uint64_t> count{0};
};

template <class T>
    requires((stream_line_bytes - sizeof(std::uint64_t)) % sizeof(T) == 0)
struct alignas(stream_line_bytes) LineWithCount<T> {
    static constexpr std::size_t items = stream_line_items<T, CountPlace::in_the_line>;

    RingCells<T, items> cells{};
    Atomic<std::uint64_t> count{0};
};

// One line whose items fill it.
template <class T>
struct alignas(stream_line_bytes) LineOfItems {
    static constexpr std::size_t items = stream_line_items<T, CountPlace::in_its_own_line>;

    RingCells<T, items> cells{};
};

// The one count of lines of items, and an empty line.  A core can fetch the
// line beside the one that it reads, and the line of the count changes at each
// push.
struct alignas(2 * stream_line_bytes) CountLine {
    Atomic<std::uint64_t> count{0};
    FixedArray<std::uint8_t, 2 * stream_line_bytes - sizeof(Atomic<std::uint64_t>)> const pad{};
};
struct NoCountLine final {};

}  // namespace detail

template <class T, std::size_t Lines, CountPlace Where>
    requires StreamLineValue<T, Where> && IndexCount<Lines>
class[[= ::foundation::transfer::handoff_cell{}]] StreamLines : ::foundation::Pinned<StreamLines<T, Lines, Where>> {
    using Line = std::conditional_t<Where == CountPlace::in_the_line, detail::LineWithCount<T>, detail::LineOfItems<T>>;
    using CountHome = std::conditional_t<Where == CountPlace::in_the_line, detail::NoCountLine, detail::CountLine>;

    [[no_unique_address]] CountHome home_{};
    alignas(2 * detail::stream_line_bytes) Line lines_[Lines]{};

public:
    static constexpr std::size_t line_items = Line::items;
    static constexpr std::size_t line_count = Lines;
    // The bytes of one line, with its count when that stands in the line.
    static constexpr std::size_t line_bytes = sizeof(Line);
    using SlotIndex = Index<line_items>;

private:
    static constexpr std::uint64_t line_bytes_ = line_bytes;
    // True when the copy of a part of a line always stands in line (store_few of
    // foundation/core/RingCells.h): the items of a line take at most two lines of the
    // cache.
    static constexpr bool is_short_line_ = line_items * sizeof(T) <= 2 * detail::stream_line_bytes;
    static_assert(Lines * line_bytes_ < std::uint64_t{1} << 32,
                  "StreamLines: a place is a count of bytes in 32 bits, so the lines of one ring take less than 4 GB");

public:
    class LinePlace;

    // The place of one item (the places).  The seal of a place and of a span refuses a copy
    // from bytes, so only the lines make one.  The seal has no ==, so no == is a default.
    class CellPlace final {
        std::uint64_t bytes_ = 0;
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
        constexpr explicit CellPlace(std::uint64_t bytes) noexcept : bytes_{bytes} {}
        friend class StreamLines;

    public:
        [[nodiscard]] friend constexpr bool operator==(CellPlace left, CellPlace right) noexcept {
            return left.bytes_ == right.bytes_;
        }
    };

    // The place of one line (the places).
    class LinePlace final {
        std::uint64_t bytes_ = 0;
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
        constexpr explicit LinePlace(std::uint64_t bytes) noexcept : bytes_{bytes} {}
        friend class StreamLines;

    public:
        [[nodiscard]] friend constexpr bool operator==(LinePlace left, LinePlace right) noexcept {
            return left.bytes_ == right.bytes_;
        }

        // The line that comes steps lines later in the ring.  steps is less than
        // the count of the lines.
        [[nodiscard, gnu::always_inline]] constexpr LinePlace after(std::uint64_t steps) const noexcept {
            CRUCIBLE_PRE(steps < Lines);
            std::uint64_t const bytes = steps * line_bytes_;
            // The walk goes around the end of the lines one time in a lap.
            if (bytes_ >= bytes) [[likely]]
                return LinePlace{bytes_ - bytes};
            return LinePlace{bytes_ + (Lines - steps) * line_bytes_};
        }
        // The next line of the ring.
        [[nodiscard, gnu::always_inline]] constexpr LinePlace next() const noexcept { return after(1); }

        // True for one line of each Every lines in memory, and for the first line
        // of each lap.  So a walk meets such a line at least one time in Every
        // lines.
        template <std::uint64_t Every>
            requires(Every > 0)
        [[nodiscard, gnu::always_inline]] constexpr bool is_each() const noexcept {
            return bytes_ / line_bytes_ % Every == 0 || bytes_ == (Lines - 1) * line_bytes_;
        }
    };

    // The place of one item and the place of its line.
    struct CellInLine final {
        CellPlace cell;
        LinePlace line;
    };

    // The slots of one line that a side of the ring can use with no look at the
    // other side: the cell of its cursor, and the end of the slots.  It is one
    // word, so a step is one add and one store, and a move of a side loads the
    // whole word that the last step stored.
    class Span final {
        std::uint64_t word_ = 0;
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
        constexpr explicit Span(std::uint64_t word) noexcept : word_{word} {}
        friend class StreamLines;

        // The two halves of the word: the place of the cursor and the place of the end.
        [[nodiscard, gnu::always_inline]] constexpr std::uint64_t cursor_() const noexcept {
            return static_cast<std::uint32_t>(word_);
        }
        [[nodiscard, gnu::always_inline]] constexpr std::uint64_t end_() const noexcept { return word_ >> 32; }

    public:
        // The slots of line from slot to end.  end is at least one, so the end of
        // a span tells its line.  No other door makes a span of new numbers, so the line of
        // each span lies in the ring.
        [[nodiscard, gnu::always_inline]] static constexpr Span over(LinePlace line, std::uint64_t slot,
                                                                     std::uint64_t end) noexcept {
            CRUCIBLE_PRE(slot <= end && end >= 1 && end <= line_items);
            return Span{(line.bytes_ + slot * sizeof(T)) | (line.bytes_ + end * sizeof(T)) << 32};
        }

        // The same span, for a move of a side that must load the word by itself
        // (take_word_alone of foundation/core/RingCells.h).
        [[nodiscard, gnu::always_inline]] constexpr Span loaded_alone() const noexcept {
            return Span{detail::take_word_alone(word_)};
        }

        // True when the side used each slot of the span.
        [[nodiscard, gnu::always_inline]] constexpr bool is_done() const noexcept { return cursor_() == end_(); }
        // The cell of the cursor, with the step to the next slot, or no cell when the side used
        // each slot of the span.  So no caller gets the bytes after the slots, which can be the
        // count of the line or lie after the last line.  The add stays in the low half of the
        // word, because the cursor stays at the end or before it.
        [[nodiscard, gnu::always_inline]] constexpr Option<CellPlace> take_cell() noexcept {
            if (is_done()) return none;
            CellPlace const cell{cursor_()};
            word_ += sizeof(T);
            return Option<CellPlace>::some(cell);
        }

        // True when a done span ends with the last slot of its line.
        [[nodiscard, gnu::always_inline]] constexpr bool is_at_line_end() const noexcept {
            return (cursor_() - 1) % line_bytes_ == line_items * sizeof(T) - 1;
        }
        // Gives a done span count slots more.  They lie in its line, so the add stays in
        // the high half of the word.  The cursor of a done span is its end, so the check of the
        // slots keeps the end in the line of the span.
        [[gnu::always_inline]] constexpr void grow(std::uint64_t count) noexcept {
            CRUCIBLE_PRE(is_done() && count <= line_items - slot());
            word_ += count * sizeof(T) << 32;
        }

        // The line of the span.
        [[nodiscard, gnu::always_inline]] constexpr LinePlace line() const noexcept {
            return LinePlace{(end_() - 1) / line_bytes_ * line_bytes_};
        }
        // The slot of the cursor in that line, from zero to line_items.
        [[nodiscard, gnu::always_inline]] constexpr std::uint64_t slot() const noexcept {
            return (cursor_() - line().bytes_) / sizeof(T);
        }
    };

    // The slots of one line that a producer can use, with the count of its items, in two numbers.
    // A step changes the cursor alone, so a position in memory takes one store for each item and
    // not two.  The places are counts of items and not of bytes, so the count of the items is one
    // add away: base_ + cursor_.  The store of an item asks the other core for the line, and the
    // count goes into that line after it.  So the place is ready first, and the count follows.
    //
    // End of the span
    //   A span reaches to the end of its line, so a cursor behind the last slot tells alone that
    //   the span is done.  A line for which the ring has less room is short.  It gives its slots
    //   one at a time, and the side looks at the room before each of them.  The cursor of a short
    //   line holds its place in the high half and the slot behind a line in the low half.  So one
    //   test with a constant sends each step to that look when it needs one.
    class CountedSpan final {
        // The bytes of the count lie behind the items.  So the cursor stays inside its line, also
        // behind the last slot, and it tells the line alone.
        static_assert(Where == CountPlace::in_the_line, "CountedSpan: only a line with its count in it has a byte "
                                                        "behind its last item");
        static_assert(line_bytes_ % sizeof(T) == 0, "CountedSpan: the bytes of a line are those of whole items");
        // The items that fill the bytes of a line, with the bytes of its count.
        static constexpr std::uint64_t pitch_ = line_bytes_ / sizeof(T);

        // The place of the next cell, in items from the first line in memory, or the cursor of a
        // short line (the end of the span).
        std::uint64_t cursor_ = line_items;
        // The count of the items before the next one, less the cursor.  It is less than zero while
        // the ring has few items behind it.
        //
        // GCC joins the two stores of a move into one vector store when both numbers have one type.
        // The base then goes through a vector register at each step of a session, and a loop of
        // steps on one thread takes 1.7 times as long.  So the signed type of the base is a part of
        // the speed.
        std::int64_t base_ = 0;
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
        constexpr CountedSpan(std::uint64_t cursor, std::int64_t base) noexcept : cursor_{cursor}, base_{base} {}
        friend class StreamLines;

        // The span behind count items, whose last one lies before slot of line.  The ring has free
        // slots after it.  slot is at least one, so the place of a short line is never zero.
        [[nodiscard, gnu::always_inline]] static constexpr CountedSpan
        behind_(LinePlace line, std::uint64_t slot, std::uint64_t free, std::uint64_t count) noexcept {
            CRUCIBLE_PRE(slot >= 1 && slot <= line_items);
            std::uint64_t const place = line.bytes_ / sizeof(T) + slot;
            std::uint64_t const cursor = slot + free < line_items ? place << 32 | line_items : place;
            return CountedSpan{cursor, wrapping_narrow<std::int64_t>(count - cursor)};
        }
        // The place of the next cell, also of a short line.  The lines take less than 4 GB, so a
        // place fits into 32 bits.
        [[nodiscard, gnu::always_inline]] constexpr std::uint64_t place_() const noexcept {
            std::uint64_t const waiting = cursor_ >> 32;
            return waiting != 0 ? waiting : cursor_;
        }

    public:
        // The count of the items at which a span can start is below this limit.  So no
        // sequence of steps wraps the count.
        static constexpr std::uint64_t start_limit = std::uint64_t{1} << 62;

        // The span of a producer that opens behind count items.  The last one lies before slot of
        // line.  The span is done, so the first step looks at the room.
        [[nodiscard, gnu::always_inline]] static constexpr CountedSpan behind(LinePlace line, std::uint64_t slot,
                                                                              std::uint64_t count) noexcept {
            CRUCIBLE_FATAL_INVARIANT(count < start_limit);
            return behind_(line, slot, 0, count);
        }

        // The items before the next one.
        [[nodiscard, gnu::always_inline]] constexpr std::uint64_t count() const noexcept {
            return wrapping_narrow<std::uint64_t>(base_) + cursor_;
        }
        // True when the next step needs a look at the room.
        [[nodiscard, gnu::always_inline]] constexpr bool is_done() const noexcept {
            return cursor_ % pitch_ == line_items;
        }
        // The cell of the next item and its line, with the step to the item after it, or nothing for
        // a span that is done.  So the cursor of a short line, which is no place, never gives a
        // line.  The line comes from the cursor behind the item.  With the line of the cell, the
        // two addresses share a shift, and the store of the item waits for it.
        [[nodiscard, gnu::always_inline]] constexpr Option<CellInLine> take_cell() noexcept {
            if (is_done()) return none;
            CellPlace const cell{cursor_ * sizeof(T)};
            ++cursor_;
            return Option<CellInLine>::some(CellInLine{cell, LinePlace{cursor_ / pitch_ * pitch_ * sizeof(T)}});
        }
        // The same step for a span that is done, after a look that found free slots in the ring, at
        // least one: the first cell of the next line, or the next cell of a short line.
        [[nodiscard, gnu::always_inline]] constexpr CellPlace take_cell_after_a_look(std::uint64_t free) noexcept {
            CRUCIBLE_PRE(is_done() && free >= 1);
            bool const is_at_line_end = slot() == line_items;
            LinePlace const at = is_at_line_end ? line().next() : line();
            std::uint64_t const first = is_at_line_end ? 0 : slot();
            *this = behind_(at, first + 1, free - 1, count() + 1);
            return CellPlace{at.bytes_ + first * sizeof(T)};
        }
        // Goes behind items more, which the producer wrote with no step.  The last one of them
        // lies before slot of line, and the ring has free slots after it.
        [[gnu::always_inline]] constexpr void go_behind(LinePlace line, std::uint64_t slot, std::uint64_t items,
                                                        std::uint64_t free) noexcept {
            *this = behind_(line, slot, free, count() + items);
        }
        // The same span, for a move of a side that must load the cursor by itself
        // (take_word_alone of foundation/core/RingCells.h).
        [[nodiscard, gnu::always_inline]] constexpr CountedSpan loaded_alone() const noexcept {
            return CountedSpan{detail::take_word_alone(cursor_), base_};
        }

        // The line of the span.
        [[nodiscard, gnu::always_inline]] constexpr LinePlace line() const noexcept {
            return LinePlace{place_() / pitch_ * pitch_ * sizeof(T)};
        }
        // The slot of the next item in that line, from one to line_items.
        [[nodiscard, gnu::always_inline]] constexpr std::uint64_t slot() const noexcept { return place_() % pitch_; }
    };

    StreamLines() noexcept = default;

    // The line of the item that comes after count items of the ring.  The count
    // goes through two divisions, so a side asks for it only when it opens.
    [[nodiscard]] static constexpr LinePlace line_of(std::uint64_t count) noexcept {
        return LinePlace{(Lines - 1 - count / line_items % Lines) * line_bytes_};
    }

    // Writes one item.
    [[gnu::always_inline]] void store_item(CellPlace cell, T const& value) noexcept {
        detail::copy_fresh_bytes_(bytes_of_lines_() + cell.bytes_, value);
    }

    // Reads one item.
    [[nodiscard, gnu::always_inline]] T load_item(CellPlace cell) const noexcept {
        T value{};
        void* const target = __builtin_addressof(value);
        ::foundation::os::copy_fixed<sizeof(T), ::foundation::os::RunRelation::apart>(
            static_cast<unsigned char*>(target), bytes_of_lines_() + cell.bytes_);
        return value;
    }

    // Writes items into one line from slot on.  They end at the end of the line or
    // before it.  Complexity: linear in the items, which are at most line_items.
    [[gnu::always_inline]] void store_part(LinePlace line, SlotIndex slot, View<T const> items) noexcept {
        if constexpr (is_short_line_) {
            at_(line).cells.store_few(slot, items);
        } else {
            CRUCIBLE_PRE(items.size() <= line_items - slot.raw());
            at_(line).cells.store_run(slot, items);
        }
    }

    // Writes each item of one line, with a copy of a constant size.
    [[gnu::always_inline]] void store_line(LinePlace line, View<T const, line_items> items) noexcept {
        at_(line).cells.store_all(items);
    }

    // Reads the items of one line from slot on into out.  They end at the end of
    // the line or before it.  Complexity: linear in the items.
    [[gnu::always_inline]] void load_part(LinePlace line, SlotIndex slot, View<T> out) const noexcept {
        if constexpr (is_short_line_) {
            at_(line).cells.load_few(slot, out);
        } else {
            CRUCIBLE_PRE(out.size() <= line_items - slot.raw());
            at_(line).cells.load_run(slot, out);
        }
    }

    // Reads each item of one line, with a copy of a constant size.
    [[gnu::always_inline]] void load_line(LinePlace line, View<T, line_items> out) const noexcept {
        at_(line).cells.load_all(out);
    }
    // The same read into the run of a frame, which a frame door lends.
    template <::foundation::brand::IsBrand Brand>
    [[gnu::always_inline]] void load_line(LinePlace line, ViewMut<T, Brand, line_items> const& out) const noexcept {
        at_(line).cells.load_all(out);
    }

    // Lends count items of one line from slot on to body, in place.  They end at
    // the end of the line or before it.  Complexity: the cost of body.
    template <class Body>
        requires RingLendValue<T> && CellRunBody<Body, T>
    [[gnu::always_inline]] void lend_part(LinePlace line, SlotIndex slot, std::size_t count,
                                          Body&& body) const noexcept {
        static_cast<void>(at_(line).cells.lend_run(slot, count, static_cast<Body&&>(body)));
    }

    // Lends each item of one line to body, in place, as a View whose size the body
    // sees as a constant.  Complexity: the cost of body.
    template <class Body>
        requires RingLendValue<T> && CellRunBody<Body, T>
    [[gnu::always_inline]] void lend_line(LinePlace line, Body&& body) const noexcept {
        at_(line).cells.lend_all(static_cast<Body&&>(body));
    }

    // Makes the core of the consumer the one holder of the cache lines of the items of line.  A
    // line starts at a line of the cache, so this takes the last item byte of each cache line.
    // The consumer read each item that holds such a byte, and no published tail gives one back.
    // A line with its count in it is one cache line, so there the last item is enough.
    [[gnu::always_inline]] void own_line(LinePlace line) noexcept {
        constexpr std::uint64_t item_bytes = line_items * sizeof(T);
#pragma GCC unroll 4
        for (std::uint64_t bytes = 0; bytes < line_bytes_; bytes += detail::stream_line_bytes) {
            std::uint64_t const end = bytes + detail::stream_line_bytes;
            detail::own_bytes_(bytes_of_lines_() + line.bytes_ + (end < item_bytes ? end : item_bytes) - 1, 1);
        }
    }
    // The same for the items from slot on.  The consumer read each of them, and no published
    // tail gives one back.
    [[gnu::always_inline]] void own_from(LinePlace line, SlotIndex slot) noexcept { at_(line).cells.own_from(slot); }

    // Asks the cache for a line of the ring.  The hint changes no value.
    [[gnu::always_inline]] void prefetch(LinePlace line) const noexcept {
        for (std::uint64_t bytes = 0; bytes < line_bytes_; bytes += detail::stream_line_bytes)
            __builtin_prefetch(bytes_of_lines_() + line.bytes_ + bytes, 0, 3);
    }

    // Publishes count, the items of the ring up to and with the item of cell.
    [[gnu::always_inline]] void publish(CellPlace cell, std::uint64_t count) noexcept {
        if constexpr (Where == CountPlace::in_the_line) {
            at_(LinePlace{cell.bytes_ / line_bytes_ * line_bytes_}).count.store_release(count);
        } else {
            home_.count.store_release(count);
        }
    }

    // Publishes count, the items of the ring up to and with some item of line.
    [[gnu::always_inline]] void publish(LinePlace line, std::uint64_t count) noexcept {
        if constexpr (Where == CountPlace::in_the_line) {
            at_(line).count.store_release(count);
        } else {
            home_.count.store_release(count);
        }
    }

    // The published count that line can tell: the items up to the last one of line
    // with in_the_line, and the items of the ring with in_its_own_line.
    [[nodiscard, gnu::always_inline]] std::uint64_t published_count(LinePlace line) const noexcept {
        if constexpr (Where == CountPlace::in_the_line) {
            return at_(line).count.load_acquire();
        } else {
            return home_.count.load_acquire();
        }
    }

private:
    // The line of a place, of a const ring or of a plain one.  Two kinds of lines take their
    // address from the first byte and the bytes of the place, because an index costs more there.
    // The rates are those of an EPYC 9754:
    //   - A line whose bytes are no power of two, such as the 192 bytes of 8 items of 24.  Its
    //     index needs a division, and GCC makes it from multiplies.  A ring with pushes of 16
    //     such items and single pops then gave 7 to 12 % fewer items per second.
    //   - A line that holds its count.  Its index takes a mask, and each loop of a side of the
    //     ring then had 7 to 14 instructions more.  With items of 8 bytes, single pushes and
    //     pops gave 1 to 2 % fewer items per second, and batches of 16 gave 3 % fewer.
    // Only the lines make a place, and they make it at the start of a line, so an element of the
    // array lies there.
    //
    // Each other line is an element of the array, such as the 64 bytes of 4 items of 16.  Batches
    // of 16 of these items were faster that way in two runs, 951 against 755 and 982 against 834
    // M items per second.  A mask less explains no such difference, and its cause is not known.
    template <class Self>
    [[nodiscard, gnu::always_inline]] auto& at_(this Self& self, LinePlace line) noexcept {
        constexpr bool is_power_of_two = (line_bytes_ & (line_bytes_ - 1)) == 0;
        if constexpr (is_power_of_two && Where == CountPlace::in_its_own_line) {
            return self.lines_[line.bytes_ / line_bytes_];
        } else {
            using Seen = std::conditional_t<std::is_const_v<Self>, Line const, Line>;
            using Storage = std::conditional_t<std::is_const_v<Self>, void const, void>;
            Storage* const first_byte = self.bytes_of_lines_() + line.bytes_;
            return *__builtin_launder(static_cast<Seen*>(first_byte));
        }
    }

    // The bytes of the lines.  An item is a copy of bytes (RingCellValue), so the
    // access of one item copies them from or to its cell.
    [[nodiscard, gnu::always_inline]] unsigned char* bytes_of_lines_() noexcept {
        return static_cast<unsigned char*>(static_cast<void*>(lines_));
    }
    [[nodiscard, gnu::always_inline]] unsigned char const* bytes_of_lines_() const noexcept {
        return static_cast<unsigned char const*>(static_cast<void const*>(lines_));
    }
};

}  // namespace foundation::core
