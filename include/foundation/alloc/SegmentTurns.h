#pragma once

// The segments of a buffer that one writer fills and one reader empties, turn after
// turn: which segment holds the rows of a turn, and which segments are free.  A turn is
// a run of rows of the buffer that has the length of a segment, and the turns count from
// zero and never wrap.  The class holds no row and calls no kernel.  It gives names of
// segments, and its owner holds the memory.
//
//   SegmentTurns<Most, Order>(alloc, live, late)
//                          the turns of a buffer of at most live live turns, a power of
//                          two.  The buffer has provided_for(live) segments and late ones
//                          after them, at most Most in all.  Each one is free, and none
//                          has pages
//   segment_count()        the count of the segments of the buffer
//   ready_count()          the count of the free segments with pages, at one moment for
//                          each word of the set
//
// The writer
//   enter(turn)            takes a free segment for the turn, and gives its name and
//                          whether it has pages.  A segment with pages comes first, in
//                          the TakeOrder of the type.  A turn without pages takes a
//                          late segment first.  So the writer makes no page in a segment
//                          that the keeper fills
//   prepare_enter(turn)    asks the cache for the lines of that enter, and gives the
//                          segment that it probably takes, as a hint
//
// A reader of a live turn, and the releaser
//   segment_of(turn)       the segment that holds the turn
//   leave(turn)            the end of a turn with each of its rows written: its segment is
//                          free.  The writes made each page of it, so it has pages
//   leave_unfilled(turn)   the end of a turn whose writer stopped before its last row, such
//                          as at a reset: its segment is free, and it can lack pages
//
// The keeper, one thread at a time, such as the thread of the releaser
//   provide_one(lead, fill, from)
//                          with fewer than lead ready segments, takes one without pages
//                          and calls fill(segment), which gives true when the pages
//                          stand.  True when the segment is ready then.  The lowest
//                          segment from the position from on goes first, and then the
//                          lowest one of all.  It takes no late segment
//   give_back_one(keep, give)
//                          with more than keep ready segments, takes the highest one and
//                          calls give(segment), which gives true when the pages went
//                          back.  True when the segment has no pages then
//   highest_ready()        the highest ready segment, or none
//   give_back(segment, give)
//                          the step of give_back_one for a segment by its name.  False
//                          when it is not ready any more
//   give_back_range(first, end, give)
//                          takes the segments from first up to end when each one is free,
//                          and calls give() one time, which gives true when the pages of
//                          the range went back.  Each of them is cold then.  When one is
//                          not free, or give() gives false, each one stays in its set
//   give_back_cold(first, end, give)
//                          takes each cold segment from first up to end, one after the
//                          other, and calls give(segment).  A cold segment can hold some
//                          pages, such as a part of a huge page of the segment before it
//
// Owner of a segment
//   A free segment is in one of two sets.  Each page of a ready one stands, and a cold one
//   can lack pages.  The thread that takes a segment out of a set owns it, until it puts
//   the segment into a set.  The writer owns the segment of a turn from enter up to the
//   leave of the releaser.  The put is a release and the take an acquire (AtomicBitSet), so
//   the next owner sees each access of the one before.
//
//   Each leave and each step of the keeper writes the sets.  So they stand on cache lines
//   of their own, and a field that a writer or a reader reads at each row shares none.
//
// Room
//   The owner of the buffer tests its room before a write, and the turns rely on it:
//   when the writer enters a turn, the turns before it from turn - live on are the only
//   live ones.  The releaser leaves a turn before it publishes the release that gives
//   the room of the turn to the writer.  So of live + 2 segments or more, live ones at most
//   are in use at an enter, and the keeper holds one at most.  One free segment at least
//   is in a set at each moment, and a take never waits for a different thread.  A give-back
//   of a range holds more, so it takes only a buffer with as many more late segments.
//
//   A search reads the ready set and then the cold one.  The keeper can move a segment
//   from the cold set to the ready one between the two reads, and the search then finds
//   nothing and starts again.  Each such miss needs a move of the keeper, and the keeper
//   makes at most lead of them before its steps end.
//
// Table
//   The segment of a turn stands in a table of 2 * live places, at the place turn modulo
//   its length.  The writer writes a place before it publishes a row of the turn, and it
//   writes the same place again 2 * live turns later, after the release of each turn that
//   used it.  So the places are plain memory.  The writer must read the release with an
//   acquire before it enters the turn: that orders the last read of a place by the releaser
//   before the next write.

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/AtomicBitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Index.h>
#include <foundation/core/PowerOfTwo.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The domain of the count of the live turns of a buffer.
struct LiveTurnsTag final {};
using LiveTurns = core::PowerOfTwo<LiveTurnsTag, std::uint64_t>;

// Which free segment with pages the writer takes.
//   lowest    the lowest one.  A buffer that stays small uses the same segments again and
//             again, and its high segments can go back whole
//   in_turn   the next one after the segment of the turn before, and then from the lowest
//             one on.  Each segment with pages rests for the longest time, so its lines
//             left the caches of the readers before the writer needs them.  The buffer has
//             the same segments with pages in both orders
enum class TakeOrder : std::uint8_t {
    lowest,
    in_turn,
};

template <std::size_t Most, TakeOrder Order = TakeOrder::lowest>
class SegmentTurns final : ::foundation::Pinned<SegmentTurns<Most, Order>> {
public:
    using Segment = core::Index<Most>;

    // The segments past the live ones: the one that the writer takes for its next turn,
    // and the one that the keeper holds (the room).
    static constexpr std::size_t kSpareSegments = 2;
    static_assert(Most > kSpareSegments, "the turns need a segment for one live turn");

    // The most segments of one give-back of a range.
    static constexpr std::uint64_t kMostHeld = 64;

    // The largest count of live turns of the type.
    static constexpr std::size_t kMostLive = Most - kSpareSegments;

    // The segment of a turn that the writer entered.
    struct Entered {
        Segment segment;
        bool has_pages = false;
    };

    // The segments that the keeper provides for live turns.  The segments after them are the late
    // ones.
    [[nodiscard]] static constexpr std::size_t provided_for(std::uint64_t live) noexcept {
        return live + kSpareSegments;
    }

    // The most bytes of the heap of the table for so many live turns.
    [[nodiscard]] static constexpr core::ByteCount most_table_bytes(core::ElementCount live) noexcept {
        return block_bytes(core::ByteCount{core::strict_mul(live.raw(), 2 * sizeof(std::uint32_t))});
    }

    // The allocation capability is for the table.  Complexity: O(live + late).
    SegmentTurns(core::Alloc allocation, LiveTurns live, std::size_t late = 0) noexcept
        : live_{live},
          count_{provided_for(live.value()) + late},
          table_{core::mint_heap_array(
              allocation,
              core::HeapCount<std::uint32_t>::expect_fits(2 * live.value(), "the table of the turns holds each place"),
              std::uint32_t{0})} {
        CRUCIBLE_FATAL_INVARIANT(live.value() <= kMostLive && late <= Most - provided_for(live.value()));
        for (std::size_t position = 0; position < segment_count(); ++position)
            cold_.set(segment_at_(position));
    }

    [[nodiscard]] std::size_t segment_count() const noexcept { return count_; }

    // The keeper asks for it at each of its steps.  Complexity: O(segment_count() / 64).
    [[nodiscard]] std::size_t ready_count() const noexcept {
        return ready_.count_before(core::Index<Most + 1>::check(count_).expect("a buffer has at most Most segments"));
    }

    // The body is out of line, because a writer enters a turn one time for each segment.
    // Complexity: O(segment_count() / 64) for a search, and a search again for each
    // segment that the keeper moves in between.
    CRUCIBLE_NOINLINE Entered enter(std::uint64_t turn) noexcept {
        Entered const entered = take_(start_of_(turn));
        table_.set(place_of_(turn), static_cast<std::uint32_t>(entered.segment.raw()));
        return entered;
    }

    // Asks the cache for the lines that enter(turn) writes, for the writer some rows before that
    // call.  It gives the ready segment that the enter takes when no thread changes the ready set in
    // between.  So the answer is only a hint, and the writer owns nothing by it.  Complexity:
    // O(Most / 64).
    [[nodiscard]] core::Option<Segment> prepare_enter(std::uint64_t turn) const noexcept {
        core::prefetch<core::PrefetchAccess::write, 3>(ready_);
        core::prefetch<core::PrefetchAccess::write, 3>(
            *table_.get(place_of_(turn)).expect("a turn has its place in the table"));
        std::size_t const start = start_of_(turn);
        core::Option<Segment> const after = ready_.first_in(segment_at_(start), end_at_(count_));
        return after.is_some() ? after : ready_.first_in(segment_at_(0), end_at_(start));
    }

    // The turn is live: the writer published a row of it, and the releaser did not leave
    // it.  O(1).
    [[nodiscard]] Segment segment_of(std::uint64_t turn) const noexcept {
        return segment_at_(*table_.get(place_of_(turn)).expect("a turn has its place in the table"));
    }

    // The writer wrote each row of the turn.  The caller reads no row of it after the call,
    // and it publishes the release of the turn only after the call (the room).  O(1).
    void leave(std::uint64_t turn) noexcept { ready_.set(segment_of(turn)); }

    // The same for a turn that the writer entered and did not write to its end.  The pages
    // that its rows made stay until the next take of the segment, and a later fill makes the
    // others.  A give-back names ready segments only, so it does not give these pages back.  O(1).
    void leave_unfilled(std::uint64_t turn) noexcept { cold_.set(segment_of(turn)); }

    // Complexity: O(segment_count() / 64), and one call of fill.
    template <class Fill>
        requires ::foundation::linear::LentNothrowCallTo<bool, Fill const&, Segment>
    [[nodiscard]] bool provide_one(std::size_t lead, Fill const& fill, std::uint64_t from = 0) noexcept {
        if (ready_count() >= lead) return false;
        std::size_t const end = provided_for(live_.value());
        std::size_t const first = core::min(from, std::uint64_t{end});
        core::Option<Segment> found = take_from_(cold_, first, end);
        if (found.is_none()) found = take_from_(cold_, 0, first);
        for (Segment const segment : found) {
            bool const has_pages = ::foundation::linear::call_lent(fill, segment);
            (has_pages ? ready_ : cold_).set(segment);
            return has_pages;
        }
        return false;
    }

    // The highest ready segments go first, so the low ones stay for the writer.
    // Complexity: O(the count of the segments), and one call of give.
    template <class Give>
        requires ::foundation::linear::LentNothrowCallTo<bool, Give const&, Segment>
    [[nodiscard]] bool give_back_one(std::size_t keep, Give const& give) noexcept {
        if (ready_count() <= keep) return false;
        for (Segment const highest : highest_ready())
            return give_back(highest, give);
        return false;
    }

    // The highest ready segment at one moment.  Complexity: O(the count of the segments).
    [[nodiscard]] core::Option<Segment> highest_ready() const noexcept {
        for (std::size_t position = segment_count(); position-- > 0;) {
            Segment const segment = segment_at_(position);
            if (ready_.test(segment)) return core::some(segment);
        }
        return core::none;
    }

    // The writer can take the segment before the call does, and nothing goes back then.
    // Complexity: O(1), and one call of give.
    template <class Give>
        requires ::foundation::linear::LentNothrowCallTo<bool, Give const&, Segment>
    [[nodiscard]] bool give_back(Segment segment, Give const& give) noexcept {
        if (!ready_.take(segment)) return false;
        bool const is_given = ::foundation::linear::call_lent(give, segment);
        (is_given ? cold_ : ready_).set(segment);
        return is_given;
    }

    // The range has at most kMostHeld segments, and the buffer has one segment more than the live
    // ones and the range (the room).  Complexity: O(end - first), and one call of give.
    template <class Give>
        requires ::foundation::linear::LentNothrowCallTo<bool, Give const&>
    [[nodiscard]] bool give_back_range(std::uint64_t first, std::uint64_t end, Give const& give) noexcept {
        CRUCIBLE_PRE(first < end && end - first <= kMostHeld && end <= segment_count());
        CRUCIBLE_PRE(segment_count() > live_.value() + (end - first));
        std::uint64_t was_ready = 0;
        std::uint64_t taken = first;
        for (; taken < end; ++taken) {
            Segment const segment = segment_at_(taken);
            if (ready_.take(segment))
                was_ready |= std::uint64_t{1} << (taken - first);
            else if (!cold_.take(segment))
                break;
        }
        bool const is_given = taken == end && ::foundation::linear::call_lent(give);
        for (std::uint64_t position = first; position < taken; ++position) {
            bool const has_pages = !is_given && (was_ready >> (position - first) & 1) != 0;
            (has_pages ? ready_ : cold_).set(segment_at_(position));
        }
        return is_given;
    }

    // Complexity: O(end - first), and one call of give for each segment that it takes.
    template <class Give>
        requires ::foundation::linear::LentNothrowCallTo<bool, Give const&, Segment>
    void give_back_cold(std::uint64_t first, std::uint64_t end, Give const& give) noexcept {
        for (std::uint64_t position = first; position < core::min(end, std::uint64_t{segment_count()}); ++position) {
            Segment const segment = segment_at_(position);
            if (!cold_.take(segment)) continue;
            static_cast<void>(::foundation::linear::call_lent(give, segment));
            cold_.set(segment);
        }
    }

private:
    using Set = core::AtomicBitSet<Most>;

    [[nodiscard]] static Segment segment_at_(std::size_t position) noexcept {
        return Segment::check(position).expect("a segment of a buffer is one of its segments");
    }

    [[nodiscard]] static core::Index<Most + 1> end_at_(std::size_t position) noexcept {
        return core::Index<Most + 1>::check(position).expect("a buffer has at most Most segments");
    }

    [[nodiscard]] std::size_t place_of_(std::uint64_t turn) const noexcept { return turn & (2 * live_.value() - 1); }

    // The position at which the search for a ready segment of the turn starts.  In turn, it is the one
    // after the segment of the turn before, whose place only the writer wrote.  The first turn of a
    // buffer finds zero there.
    [[nodiscard]] std::size_t start_of_(std::uint64_t turn) const noexcept {
        if constexpr (Order == TakeOrder::lowest)
            return 0;
        else
            return (std::size_t{segment_of(turn - 1).raw()} + 1) % count_;
    }

    // Takes the lowest segment of a set in the positions from first up to end.
    [[nodiscard]] static core::Option<Segment> take_from_(Set& set, std::size_t first, std::size_t end) noexcept {
        if (first >= end) return core::none;
        return set.take_first_in(segment_at_(first), end_at_(end));
    }

    // Takes a segment of the ready set, from the position start on and then before it, or else a cold
    // one.
    [[nodiscard]] Entered take_(std::size_t start) noexcept {
        std::size_t const provided = provided_for(live_.value());
        for (;;) {
            for (Segment const segment : take_from_(ready_, start, count_))
                return {.segment = segment, .has_pages = true};
            for (Segment const segment : take_from_(ready_, 0, start))
                return {.segment = segment, .has_pages = true};
            for (Segment const segment : take_from_(cold_, provided, count_))
                return {.segment = segment, .has_pages = false};
            for (Segment const segment : take_from_(cold_, 0, provided))
                return {.segment = segment, .has_pages = false};
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    alignas(64) Set ready_{};
    alignas(64) Set cold_{};
    alignas(64) LiveTurns live_;
    std::size_t count_ = 0;
    core::HeapArray<std::uint32_t, core::WithHolder> table_;
};

}  // namespace foundation::alloc
