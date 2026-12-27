// The compile-time checks of foundation/core/StreamLines.h.

#include <foundation/core/StreamLines.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::stream_lines_checks {

template <std::size_t Words>
struct Wide final {
    FixedArray<std::uint64_t, Words> words{};
};
struct Signal final {};

// The items of one line.  Beside a count, a line has the items that fit into 56 bytes.
// With no count, whole items fill whole lines, so 8 items of 24 bytes take three lines of
// the cache.
static_assert(stream_line_items<std::uint8_t, CountPlace::in_the_line> == 56);
static_assert(stream_line_items<std::uint64_t, CountPlace::in_the_line> == 7);
static_assert(stream_line_items<Wide<2>, CountPlace::in_the_line> == 3);
static_assert(stream_line_items<Wide<7>, CountPlace::in_the_line> == 1);
static_assert(stream_line_items<std::uint64_t, CountPlace::in_its_own_line> == 8);
static_assert(stream_line_items<Wide<2>, CountPlace::in_its_own_line> == 4);
static_assert(stream_line_items<Wide<3>, CountPlace::in_its_own_line> == 8);
static_assert(stream_line_items<Wide<8>, CountPlace::in_its_own_line> == 1);

// A value of 64 bytes leaves no room for a count, and a signal has no byte.
static_assert(StreamLineValue<Wide<7>, CountPlace::in_the_line> && !StreamLineValue<Wide<8>, CountPlace::in_the_line>);
static_assert(StreamLineValue<Wide<8>, CountPlace::in_its_own_line>);
static_assert(!StreamLineValue<Signal, CountPlace::in_the_line>
              && !StreamLineValue<Signal, CountPlace::in_its_own_line>);

// Lines with their counts take their lines and nothing else.  One count for all lines adds
// two lines before them.
static_assert(sizeof(StreamLines<std::uint64_t, 10, CountPlace::in_the_line>) == 10 * 64);
static_assert(sizeof(StreamLines<Wide<2>, 10, CountPlace::in_the_line>) == 10 * 64);
static_assert(sizeof(StreamLines<Wide<2>, 10, CountPlace::in_its_own_line>) == 12 * 64);
static_assert(sizeof(StreamLines<Wide<3>, 10, CountPlace::in_its_own_line>) == 32 * 64);
static_assert(alignof(StreamLines<std::uint64_t, 10, CountPlace::in_the_line>) == 128);

using Lines = StreamLines<std::uint64_t, 10, CountPlace::in_the_line>;

// The cells of a ring stay in place.
static_assert(!std::is_copy_constructible_v<Lines> && !std::is_move_constructible_v<Lines>);

// A span is one word, so a side moves with few words.  No caller makes a place from a
// number, and none makes one from nothing.  The line of a span over no line would lie outside
// the ring.
static_assert(sizeof(Lines::Span) == sizeof(std::uint64_t)
              && std::is_trivially_copy_constructible_v<Lines::Span> && std::is_trivially_destructible_v<Lines::Span>);
// No std::bit_cast makes a place or a span from bytes.
static_assert(!std::is_trivially_copyable_v<Lines::CellPlace> && !std::is_trivially_copyable_v<Lines::LinePlace>
              && !std::is_trivially_copyable_v<Lines::Span>);
static_assert(!std::is_constructible_v<Lines::CellPlace, std::uint32_t>
              && !std::is_constructible_v<Lines::LinePlace, std::uint64_t>
              && !std::is_constructible_v<Lines::Span, std::uint64_t>);
static_assert(!std::is_default_constructible_v<Lines::CellPlace> && !std::is_default_constructible_v<Lines::LinePlace>
              && !std::is_default_constructible_v<Lines::Span>);
// A counted span has the same doors in two words.
static_assert(sizeof(Lines::CountedSpan) == 2 * sizeof(std::uint64_t)
              && std::is_trivially_copy_constructible_v<Lines::CountedSpan>
              && std::is_trivially_destructible_v<Lines::CountedSpan>);
static_assert(!std::is_trivially_copyable_v<Lines::CountedSpan> && !std::is_default_constructible_v<Lines::CountedSpan>
              && !std::is_constructible_v<Lines::CountedSpan, std::uint64_t, std::int64_t>);

// A counted span that opens has a short line, whose cursor is no place.  It gives no cell and no
// line before a look at the room.  A step gives the two together, and both lie in the ring.
constexpr bool gives_a_line_only_with_a_cell() {
    for (std::size_t start = 0; start < Lines::line_count * Lines::line_items; ++start) {
        Lines::LinePlace const line = Lines::line_of(start);
        std::uint64_t const slot = start % Lines::line_items + 1;
        Lines::CountedSpan span = Lines::CountedSpan::behind(line, slot, start);
        if (span.take_cell().is_some() || span.line() != line) return false;
        static_cast<void>(span.take_cell_after_a_look(2 * Lines::line_items));
        for (Lines::CellInLine const& step : span.take_cell())
            if (step.line != (slot == Lines::line_items ? line.next() : line)) return false;
    }
    return true;
}
static_assert(gives_a_line_only_with_a_cell());

// The next line lies at the address before, and the walk returns to its first line.
constexpr bool walks_each_line_once() {
    Lines::LinePlace const first = Lines::line_of(0);
    Lines::LinePlace line = first;
    for (std::size_t steps = 0; steps < Lines::line_count; ++steps) {
        if (line != first.after(steps) || line != Lines::line_of(steps * Lines::line_items)) return false;
        line = line.next();
        if (line == first && steps + 1 != Lines::line_count) return false;
    }
    return line == first;
}
static_assert(walks_each_line_once());

}  // namespace foundation::core::detail::stream_lines_checks
