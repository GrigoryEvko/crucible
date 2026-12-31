#pragma once

// The segments of a buffer that one writer fills and one reader empties, turn after
// turn: which segment holds the rows of a turn, and which segments are free.  A turn is
// a run of rows of the buffer that has the length of a segment, and the turns count from
// zero and never wrap.  The class holds no row and calls no kernel.  It gives names of
// segments, and its owner holds the memory.
//
//   SegmentTurns<Most>(alloc, live)
//                          the turns of a buffer of at most live live turns, a power of
//                          two.  The buffer has live + kSpareSegments segments, at most
//                          Most of them.  Each one is free, and none has pages
//   segment_count()        the count of the segments of the buffer
//   ready_count()          the count of the free segments with pages, at one moment for
//                          each word of the set
//
// The writer
//   enter(turn)            takes a free segment for the turn, and gives its name and
//                          whether it has pages.  A segment with pages comes first, and
//                          the lowest one of them, so a buffer that stays small uses the
//                          same segments again and again
//
// A reader of a live turn, and the releaser
//   segment_of(turn)       the segment that holds the turn
//   leave(turn)            the end of a turn with each of its rows written: its segment is
//                          free.  The writes made each page of it, so it has pages
//   leave_unfilled(turn)   the end of a turn whose writer stopped before its last row, such
//                          as at a reset: its segment is free, and it can lack pages
//
// The keeper, one thread at a time, such as the thread of the releaser
//   provide_one(lead, fill)
//                          with fewer than lead ready segments, takes one without pages
//                          and calls fill(segment), which gives true when the pages
//                          stand.  True when the segment is ready then
//   give_back_one(keep, give)
//                          with more than keep ready segments, takes one of them and
//                          calls give(segment), which gives true when the pages went
//                          back.  True when the segment has no pages then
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
//   the room of the turn to the writer.  So of the live + 2 segments, live ones at most
//   are in use at an enter, and the keeper holds one at most.  One free segment at least
//   is in a set at each moment, and a take never waits for a different thread.
//
//   A search reads the ready set and then the cold one.  The keeper can move a segment
//   from the cold set to the ready one between the two reads, and the search then finds
//   nothing and starts again.  Each such miss needs a move of the keeper, and the keeper
//   makes at most lead of them before its turns end.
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
#include <foundation/contracts/Pre.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/AtomicBitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/PowerOfTwo.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The domain of the count of the live turns of a buffer.
struct LiveTurnsTag final {};
using LiveTurns = core::PowerOfTwo<LiveTurnsTag, std::uint64_t>;

template <std::size_t Most>
class SegmentTurns final : ::foundation::Pinned<SegmentTurns<Most>> {
public:
    using Segment = core::Index<Most>;

    // The segments past the live ones: the one that the writer takes for its next turn,
    // and the one that the keeper holds (the room).
    static constexpr std::size_t kSpareSegments = 2;
    static_assert(Most > kSpareSegments, "the turns need a segment for one live turn");

    // The largest count of live turns of the type.
    static constexpr std::size_t kMostLive = Most - kSpareSegments;

    // The segment of a turn that the writer entered.
    struct Entered {
        Segment segment;
        bool has_pages = false;
    };

    // The allocation capability is for the table.  Complexity: O(live).
    SegmentTurns(core::Alloc allocation, LiveTurns live) noexcept
        : live_{live},
          table_{core::mint_heap_array(
              allocation,
              core::HeapCount<std::uint32_t>::expect_fits(2 * live.value(), "the table of the turns holds each place"),
              std::uint32_t{0})} {
        CRUCIBLE_FATAL_INVARIANT(live.value() <= kMostLive);
        for (std::size_t position = 0; position < segment_count(); ++position)
            cold_.set(segment_at_(position));
    }

    [[nodiscard]] std::size_t segment_count() const noexcept { return live_.value() + kSpareSegments; }

    // Complexity: O(Most / 64 + the count).
    [[nodiscard]] std::size_t ready_count() const noexcept { return ready_.snapshot().size(); }

    // The body is out of line, because a writer enters a turn one time for each segment.
    // Complexity: O(segment_count() / 64) for a search, and a search again for each
    // segment that the keeper moves in between.
    CRUCIBLE_NOINLINE Entered enter(std::uint64_t turn) noexcept {
        Entered const entered = take_();
        table_.set(place_of_(turn), static_cast<std::uint32_t>(entered.segment.raw()));
        return entered;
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
    // that its rows made stay, and a later fill makes the others.  O(1).
    void leave_unfilled(std::uint64_t turn) noexcept { cold_.set(segment_of(turn)); }

    // Complexity: O(Most / 64), and one call of fill.
    template <class Fill>
        requires ::foundation::linear::LentNothrowCallTo<bool, Fill const&, Segment>
    [[nodiscard]] bool provide_one(std::size_t lead, Fill const& fill) noexcept {
        if (ready_count() >= lead) return false;
        for (Segment const segment : take_from_(cold_)) {
            bool const has_pages = ::foundation::linear::call_lent(fill, segment);
            (has_pages ? ready_ : cold_).set(segment);
            return has_pages;
        }
        return false;
    }

    // The highest ready segments go first, so the low ones stay for the writer.
    // Complexity: O(Most / 64 + the ready ones), and one call of give.
    template <class Give>
        requires ::foundation::linear::LentNothrowCallTo<bool, Give const&, Segment>
    [[nodiscard]] bool give_back_one(std::size_t keep, Give const& give) noexcept {
        if (ready_count() <= keep) return false;
        for (std::size_t position = segment_count(); position-- > 0;) {
            Segment const segment = segment_at_(position);
            if (!ready_.test(segment) || !ready_.take(segment)) continue;
            bool const is_given = ::foundation::linear::call_lent(give, segment);
            (is_given ? cold_ : ready_).set(segment);
            return is_given;
        }
        return false;
    }

private:
    using Set = core::AtomicBitSet<Most>;

    [[nodiscard]] static Segment segment_at_(std::size_t position) noexcept {
        return Segment::check(position).expect("a segment of a buffer is one of its segments");
    }

    [[nodiscard]] std::size_t place_of_(std::uint64_t turn) const noexcept { return turn & (2 * live_.value() - 1); }

    // Takes the lowest segment of a set.
    [[nodiscard]] core::Option<Segment> take_from_(Set& set) noexcept {
        return set.take_first_in(
            segment_at_(0), core::Index<Most + 1>::check(segment_count()).expect("a buffer has at most Most segments"));
    }

    [[nodiscard]] Entered take_() noexcept {
        for (;;) {
            for (Segment const segment : take_from_(ready_))
                return {.segment = segment, .has_pages = true};
            for (Segment const segment : take_from_(cold_))
                return {.segment = segment, .has_pages = false};
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    alignas(64) Set ready_{};
    alignas(64) Set cold_{};
    alignas(64) LiveTurns live_;
    core::HeapArray<std::uint32_t, core::WithHolder> table_;
};

}  // namespace foundation::alloc
