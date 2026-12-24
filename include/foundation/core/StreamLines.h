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
//   stream over lines in a row.  The reason is not known.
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

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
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
// signal, an empty item, has no byte to order, so it is no value of a line.
template <class T, CountPlace Where>
concept StreamLineValue = RingCellValue<T> && !detail::SignalElement<T> && stream_line_items<T, Where> != 0;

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
    using SlotIndex = Index<line_items>;

private:
    static constexpr std::uint64_t line_bytes_ = sizeof(Line);
    static_assert(Lines * line_bytes_ < std::uint64_t{1} << 32,
                  "StreamLines: a place is a count of bytes in 32 bits, so the lines of one ring take less than 4 GB");

public:
    class LinePlace;

    // The place of one item (the places).
    class CellPlace final {
        std::uint32_t bytes_ = 0;
        constexpr explicit CellPlace(std::uint32_t bytes) noexcept : bytes_{bytes} {}
        friend class StreamLines;

    public:
        [[nodiscard]] constexpr bool operator==(CellPlace const&) const noexcept = default;
    };

    // The place of one line (the places).
    class LinePlace final {
        std::uint32_t bytes_ = 0;
        constexpr explicit LinePlace(std::uint64_t bytes) noexcept : bytes_{static_cast<std::uint32_t>(bytes)} {}
        friend class StreamLines;

    public:
        [[nodiscard]] constexpr bool operator==(LinePlace const&) const noexcept = default;

        // The line that comes steps lines later in the ring.  steps is less than
        // the count of the lines.
        [[nodiscard, gnu::always_inline]] constexpr LinePlace after(std::uint64_t steps) const noexcept {
            CRUCIBLE_PRE(steps < Lines);
            std::uint64_t const bytes = steps * line_bytes_;
            return LinePlace{bytes_ >= bytes ? bytes_ - bytes : bytes_ + (Lines - steps) * line_bytes_};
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

    // The slots of one line that a side of the ring can use with no look at the
    // other side: the cell of its cursor, and the end of the slots.  It is one
    // word, so a step is one add and one store, and a move of a side loads the
    // whole word that the last step stored.
    class Span final {
        std::uint64_t word_ = 0;
        constexpr explicit Span(std::uint64_t word) noexcept : word_{word} {}
        friend class StreamLines;

        [[nodiscard, gnu::always_inline]] constexpr std::uint32_t end_() const noexcept {
            return static_cast<std::uint32_t>(word_ >> 32);
        }

    public:
        // A span over no line, for a side that holds none yet.
        constexpr Span() noexcept = default;

        // The slots of line from slot to end.  end is at least one, so the end of
        // a span tells its line.
        [[nodiscard, gnu::always_inline]] static constexpr Span over(LinePlace line, std::uint64_t slot,
                                                                     std::uint64_t end) noexcept {
            CRUCIBLE_PRE(slot <= end && end >= 1 && end <= line_items);
            return Span{(line.bytes_ + slot * sizeof(T)) | (line.bytes_ + end * sizeof(T)) << 32};
        }

        // The span as its word, and the span of such a word, for a move that loads the
        // word by itself.
        [[nodiscard, gnu::always_inline]] constexpr std::uint64_t word() const noexcept { return word_; }
        [[nodiscard, gnu::always_inline]] static constexpr Span of_word(std::uint64_t word) noexcept {
            return Span{word};
        }

        // True when the side used each slot of the span.
        [[nodiscard, gnu::always_inline]] constexpr bool is_done() const noexcept {
            return static_cast<std::uint32_t>(word_) == end_();
        }
        // The cell of the cursor.  The span is not done.
        [[nodiscard, gnu::always_inline]] constexpr CellPlace cell() const noexcept {
            return CellPlace{static_cast<std::uint32_t>(word_)};
        }
        // Goes on to the next slot.  The span is not done, so the add stays in the
        // low half of the word.
        [[gnu::always_inline]] constexpr void step() noexcept { word_ += sizeof(T); }

        // The line of the span.
        [[nodiscard, gnu::always_inline]] constexpr LinePlace line() const noexcept {
            return LinePlace{(end_() - 1) / line_bytes_ * line_bytes_};
        }
        // The slot of the cursor in that line, from zero to line_items.
        [[nodiscard, gnu::always_inline]] constexpr std::uint64_t slot() const noexcept {
            return (static_cast<std::uint32_t>(word_) - line().bytes_) / sizeof(T);
        }
    };

    StreamLines() noexcept = default;

    // The line of the item that comes after count items of the ring.  The count
    // goes through two divisions, so a side asks for it only when it opens.
    [[nodiscard]] static constexpr LinePlace line_of(std::uint64_t count) noexcept {
        return LinePlace{(Lines - 1 - count / line_items % Lines) * line_bytes_};
    }

    // Writes one item.
    [[gnu::always_inline]] void store_item(CellPlace cell, T const& value) noexcept {
        __builtin_memcpy(bytes_of_lines_() + cell.bytes_, __builtin_addressof(value), sizeof(T));
    }

    // Reads one item.
    [[nodiscard, gnu::always_inline]] T load_item(CellPlace cell) const noexcept {
        T value{};
        __builtin_memcpy(__builtin_addressof(value), bytes_of_lines_() + cell.bytes_, sizeof(T));
        return value;
    }

    // Writes items into one line from slot on.  They end at the end of the line or
    // before it.  Complexity: linear in the items, which are at most line_items.
    [[gnu::always_inline]] void store_part(LinePlace line, SlotIndex slot, View<T const> items) noexcept {
        CRUCIBLE_PRE(items.size() <= line_items - slot.raw());
        at_(line).cells.store_run(slot, items);
    }

    // Writes each item of one line, with a copy of a constant size.
    [[gnu::always_inline]] void store_line(LinePlace line, View<T const, line_items> items) noexcept {
        at_(line).cells.store_all(items);
    }

    // Reads the items of one line from slot on into out.  They end at the end of
    // the line or before it.  Complexity: linear in the items.
    [[gnu::always_inline]] void load_part(LinePlace line, SlotIndex slot, View<T> out) const noexcept {
        CRUCIBLE_PRE(out.size() <= line_items - slot.raw());
        at_(line).cells.load_run(slot, out);
    }

    // Reads each item of one line, with a copy of a constant size.
    [[gnu::always_inline]] void load_line(LinePlace line, View<T, line_items> out) const noexcept {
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

    // Asks the cache for a line of the ring.  The hint changes no value.
    [[gnu::always_inline]] void prefetch(LinePlace line) const noexcept {
        for (std::uint64_t bytes = 0; bytes < line_bytes_; bytes += detail::stream_line_bytes)
            __builtin_prefetch(bytes_of_lines_() + line.bytes_ + bytes, 0, 3);
    }

    // Publishes count, the items of the ring up to and with the item of cell.
    [[gnu::always_inline]] void publish(CellPlace cell, std::uint64_t count) noexcept {
        if constexpr (Where == CountPlace::in_the_line) {
            lines_[cell.bytes_ / line_bytes_].count.store_release(count);
        } else {
            home_.count.store_release(count);
        }
    }

    // Publishes count, the items of the ring up to and with some item of line.
    [[gnu::always_inline]] void publish(LinePlace line, std::uint64_t count) noexcept {
        publish(CellPlace{line.bytes_}, count);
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
    [[nodiscard, gnu::always_inline]] Line& at_(LinePlace line) noexcept { return lines_[line.bytes_ / line_bytes_]; }
    [[nodiscard, gnu::always_inline]] Line const& at_(LinePlace line) const noexcept {
        return lines_[line.bytes_ / line_bytes_];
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
