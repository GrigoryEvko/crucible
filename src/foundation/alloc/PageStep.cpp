// The step over the pages of a heap of the allocator of the base (the free pages
// of foundation/alloc/FreePages.h): the walk of the chunks of the heap, and the
// give-back of each run of pages that is free, aged and not clean.  The decommit is
// a door of the window in src/foundation/alloc/Root.cpp.  This file holds no
// variable: each word is a field of a HeapState or of a record of the metadata
// region.
//
// The step runs on the thread that holds the heap, or on the purger while the gate of
// the heap keeps that thread out (the visits of foundation/alloc/HeapState.h).  So no
// take and no give-back of the heap runs beside it.  Another thread that frees a block
// of the heap posts it to the inbox, and the block stays a taken slot until the owner
// drains the inbox.  Outside of a visit, the purger writes no page set, and it never
// writes a bitmap.  So a step can read the bitmap and the sets of a slab one time, and
// write a set one time at its end.  The file also holds the side of the owner of a box
// (foundation/alloc/RunBox.h).

#include <foundation/alloc/HeapState.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

constexpr UnitIndex kFirstUnit{core::StaticIndex<0>{}};

// The spin of a wait for the end of a call of the purger, before the first sleep.
constexpr os::Nanoseconds kBoxWaitSpin{std::uint64_t{50} * 1000};

// The count of the repairs of this process, after its own repair.  So the count of a child of a
// fork differs from the one of each box that its parent offered, and it changes no more.
[[nodiscard]] RepairCount present_repairs() noexcept {
    detail::repair_after_fork_();
    return RepairCount{alloc_root_.repairs()};
}

}  // namespace

namespace detail {

// The wait of the owner of a box for the end of the call that runs (foundation/alloc/RunBox.h).
// Each call of it is one step: a pause of the spin, and later a sleep of a quarter of the time that
// passed.  So the owner wakes at most a quarter of that time too late, and it makes few calls of the
// kernel.  A sleep also lets a purger on the same CPU end its call, whatever the policy of the two
// threads is.
class RunBoxWait final {
public:
    [[nodiscard]] RepairCount operator()() noexcept {
        os::MonotonicStamp const now = os::monotonic_nanoseconds();
        if (!has_started_) start_ = now;
        has_started_ = true;
        os::Nanoseconds const waited = os::nanoseconds_since(now, start_).value_or(kBoxWaitSpin);
        // A process with no clock reads the stamp zero each time, and it sleeps from the first step on.
        if (now != os::MonotonicStamp{} && waited < kBoxWaitSpin) {
            CRUCIBLE_SPIN_PAUSE;
        } else {
            std::uint64_t const longest = core::max(waited.raw(), kBoxWaitSpin.raw()) / 4;
            static_cast<void>(os::sleep_for(os::RefusalSleepKey{}, os::Nanoseconds{longest}));
        }
        return present_repairs();
    }

private:
    os::MonotonicStamp start_{};
    bool has_started_ = false;
};

struct PageStepDoor {
    // The places of the boxes of a heap, and a list of some of them.
    using BoxPlaces = core::IndexRange<kBoxesOfHeap>;
    using PlaceList = core::FixedList<BoxPlace, kBoxesOfHeap>;

    // The way of a slice of a slow heap with boxed runs, or none when the slice does not walk.  It takes each
    // served box back and leaves its answer in it (the late answer of foundation/alloc/RunBox.h).  A box that
    // came back to the heap with no answer goes to the purger again, and when no purger serves it, it takes the
    // one call of this slice.  A box with no runs or with an answer takes the runs of the walk.  When each box is
    // full and the next slice is due, the slice makes a call of its own beside them (the bound there).  When the
    // step has no rest and the purger gives no answer for too long, the heap makes its own calls up to its next
    // look.  Complexity: O(1) for each box, and at most one call with the runs of its box.
    [[nodiscard]] static core::Option<PageReturn> choose_way_beside_boxes(HeapState& heap) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        RepairCount const now = present_repairs();
        bool has_free_box = false;
        for (BoxPlace const place : BoxPlaces{}) {
            if (boxes.is_open_at(place) && !boxes.at(place).state().waits_for_purger(now)
                && take_box_back(heap, place, now) == BoxReturn::unserved && !try_offer_box(heap, place, now)) {
                return_box(heap, place);
                return core::none;
            }
            has_free_box = has_free_box || !boxes.is_open_at(place);
        }
        SlowPath const path = path_of(heap);
        bool const has_rest = heap.page_cursor_.has_rest();
        if (!has_rest && heap.has_open_box_() && boxes.waits_too_long(path)) {
            heap.pace_ = HeapPace::alone;
            return core::none;
        }
        if (has_free_box) return core::some(PageReturn::by_purger);
        if (has_rest && boxes.is_slice_due(path)) return core::some(PageReturn::by_owner);
        return core::none;
    }

    // True when a slice of a heap that makes its own calls can walk.  Its open boxes come back, and the slice
    // makes the call for one box that no purger served.  While a call of the purger holds a box, the slice
    // makes none, because a take of this slow path could wait for that call too.  Complexity: the runs of the
    // boxes, and at most one call.
    [[nodiscard]] static bool can_walk_with_own_calls(HeapState& heap) noexcept {
        RepairCount const now = present_repairs();
        PlaceList const places = open_places(heap.run_boxes_());
        if (cancel_boxes(heap, places, now)) return false;
        for (BoxPlace const place : places) {
            if (take_box_back(heap, place, now) == BoxReturn::unserved) {
                return_box(heap, place);
                return false;
            }
        }
        return true;
    }

    // Reads each answer that waits.  A walk adds pages to the aged sets, and an answer goes by these sets
    // (the late answer of foundation/alloc/RunBox.h), so each walk starts behind this read.  Complexity: the
    // runs of the boxes.
    static void read_late_answers(HeapState& heap) noexcept {
        if (!heap.has_filled_box_()) return;
        HeapBoxes const& boxes = heap.run_boxes_();
        for (BoxPlace const place : BoxPlaces{})
            if (boxes.has_answer_at(place)) read_answer(heap, place, boxes.at(place).refused());
    }

    // Leaves each box with no runs.  The thread makes a call for each one that no purger served.
    // Complexity: the runs of the boxes, the rest of a call that runs, and one call for each box.
    static void empty_boxes(HeapState& heap) noexcept {
        if (!heap.has_filled_box_()) return;
        HeapBoxes const& boxes = heap.run_boxes_();
        take_boxes_back(heap, open_places(boxes));
        for (BoxPlace const place : open_places(boxes))
            return_box(heap, place);
        read_late_answers(heap);
    }

    // Leaves no page of the span in an open box.  The other pages of such a box stay in it.  A box with an
    // answer keeps its runs, because no later call gets them.  The kernel takes only whole pages of the
    // host, so the span grows to them.  A removed page that stays free is due at the next step.  A slow path
    // that made its call or waited for one offers no box again, because a later take of it can need one more
    // page of that box, and the purger can have the box in a call then.  The next slice offers it.  It gives
    // the marks of the open boxes that still hold a page of around, for the record of that slab or of that
    // chunk (the box marks of foundation/alloc/Metadata.h).  Complexity: O(n) for the n runs of the boxes,
    // which it reads two times, and the rest of a call that runs.
    [[nodiscard]] static BoxMarks settle_boxes(HeapState& heap, PageSpan const& pages,
                                               PageSpan const& around) noexcept {
        take_out(heap, pages.widened(HostPage{os::host_page_bytes()}));
        HeapBoxes& boxes = heap.run_boxes_();
        BoxMarks marks{};
        for (BoxPlace const place : places_with(boxes, around))
            marks = with_marks(marks, mark_of(place));
        return marks;
    }

    // Leaves no page of the span in a box (settle_boxes).
    static void take_out(HeapState& heap, PageSpan const& span) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        PlaceList const places = places_with(boxes, span);
        if (places.size() == 0) return;
        take_boxes_back(heap, places);
        bool const is_call_spent = boxes.is_call_spent(path_of(heap));
        for (BoxPlace const place : places) {
            // The purger served the box, so no later call has its pages.
            if (!boxes.is_open_at(place)) continue;
            remove_pages(heap, place, span);
            // With no purger, the next slice finds a box that nobody serves.
            if (!is_call_spent && boxes.is_open_at(place))
                static_cast<void>(try_offer_box(heap, place, present_repairs()));
        }
    }

    // Leaves no page of the chunk in a box, and no answer that waits.  A late read of an answer writes into
    // the records of its chunks, and another heap can own this chunk soon.  One event can let some chunks go,
    // so each box comes back at the first one of them, and the thread then waits for no second call.  The
    // pages that no call gave back leave the heap with their chunk.  Complexity: as settle_boxes, the runs of
    // the boxes, and at most one call.
    static void clear_boxes_of_chunk(HeapState& heap, ChunkIndex chunk) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        PageSpan const span = whole_chunk(chunk);
        PlaceList const places = places_with(boxes, span);
        if (places.size() != 0) take_boxes_back(heap, open_places(boxes));
        read_late_answers(heap);
        for (BoxPlace const place : places) {
            if (!boxes.is_open_at(place)) continue;
            if (boxes.is_call_spent(path_of(heap))) {
                remove_pages(heap, place, span);
            } else {
                return_box(heap, place);
            }
        }
    }

    // One slice of a step from the cursor, and the cursor of the rest, or a cursor
    // with no rest when the step went over each chunk of the heap.  base is the first
    // byte of the window of the heap.  The runs of the walk go back in one call at its
    // end, or they go into the boxes while a purger serves them.  Complexity: the bound of the slice.
    [[nodiscard]] static PageCursor run_slice(HeapState& heap, AddressWord base, PageCursor from, PageSliceBound bound,
                                              HostPage host, PageReturn way) noexcept {
        // A run of a whole chunk that fits no slice would stop each slice of the step.
        CRUCIBLE_FATAL_INVARIANT(bound.pages >= kPagesPerChunk);
        read_late_answers(heap);
        ClaimedHeap const claimed = heap.claimed_();
        if (way == PageReturn::by_purger && has_box_purger_(claimed))
            return fill_boxes<false>(heap, base, from, bound, host);
        FreePages found{};
        PageCursor const rest = walk_chunks<false>(heap, claimed, base, from, bound, host, found);
        if (found.has_next_) tell_due_pages_(claimed);
        give_back(heap, claimed, found);
        if (heap.has_open_box_()) {
            // The slice of a slow heap whose boxes are full (choose_way_beside_boxes).
            heap.run_boxes_().spend_call(path_of(heap));
            note_slices(heap, 1);
        }
        return rest;
    }

    // One slice of the page step of a heap at rest, for its boxes (the visits of
    // foundation/alloc/HeapState.h).  It runs on the thread of the purger, inside of the gate of the heap, and
    // it hands each box to the call that the purger makes after it.  No call of the purger runs beside it, so
    // each box has its answer or waits in the chain of a purger that serves one, and no step here waits.  A
    // step starts when each answer of the step before it is there.  The last visit of a step reads the answers, so
    // the thread has none to read when it wakes.  epoch is the count of all news, as a rest counts them.  base is the
    // first byte of the window of the heap, and a step that starts passes so many halves of chunks before its first
    // page.  Complexity: the bound of kVisitSlice.
    [[nodiscard]] static VisitEnd visit(HeapState& heap, AddressWord base, std::uint32_t epoch,
                                        std::uint32_t passed_halves) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        RepairCount const now = present_repairs();
        bool has_free_box = false;
        for (BoxPlace const place : BoxPlaces{}) {
            if (boxes.is_open_at(place) && !boxes.at(place).state().waits_for_purger(now)
                && take_box_back(heap, place, now) == BoxReturn::unserved) {
                // The owner took the box back and offered it to nobody.
                hand_box_to_call(heap, place, now);
            }
            has_free_box = has_free_box || !boxes.is_open_at(place);
        }
        bool const has_rest = heap.visit_cursor_.has_rest();
        bool const is_start = !has_rest && !heap.has_open_box_() && heap.visit_epoch_ != epoch;
        bool const can_walk = is_start || (has_rest && has_free_box);
        if (is_start) {
            heap.visit_epoch_ = epoch;
            heap.passed_halves_ = passed_halves;
            // The step of the visits stands for the one of the thread, for each flip that asked the thread up to now.  So
            // the thread walks no heap after its wake, up to the next such flip.
            heap.page_epoch_ = alloc_root_.asked_epoch(heap.claimed_());
        }
        if (can_walk) {
            read_late_answers(heap);
            heap.visit_cursor_ =
                fill_boxes<true>(heap, base, heap.visit_cursor_, kVisitSlice, HostPage{os::host_page_bytes()});
        }
        bool const has_more = heap.visit_cursor_.has_rest() || heap.has_open_box_() || heap.visit_epoch_ != epoch;
        if (!has_more) {
            read_late_answers(heap);
            return VisitEnd::step_ended;
        }
        bool const has_call = has_box_in_a_call(boxes);
        return can_walk || has_call ? VisitEnd::goes_on : VisitEnd::waits_for_chain;
    }

    // True when a visit handed a box to the call that follows it.
    [[nodiscard]] static bool has_box_in_a_call(HeapBoxes& boxes) noexcept {
        bool has_call = false;
        for (BoxPlace const place : BoxPlaces{})
            has_call = has_call || (boxes.is_open_at(place) && boxes.at(place).state().is_in_a_call());
        return has_call;
    }

    // Ends a visit of a purger that the process does not have, because a fork stopped it.  The visit can
    // have written a part of the runs of a box and of the sets of a chunk.  So each box loses its runs,
    // and the next step looks at each chunk again.  A set never loses a page that a block uses.
    // The repair of the child calls it before its end, so it reads the count of the repairs with no wait for that end.
    // Complexity: the entries of the window.
    static void forget_visit(HeapState& heap, AddressWord base) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        RepairCount const now{alloc_root_.repairs()};
        for (BoxPlace const place : BoxPlaces{}) {
            RunBoxWait wait{};
            static_cast<void>(boxes.at(place).state().take_back(now, wait));
            boxes.at(place).remove_each_run();
            boxes.note_read_of(place);
        }
        note_boxes(heap);
        heap.page_cursor_ = PageCursor{};
        heap.visit_cursor_ = PageCursor{};
        heap.passed_halves_ = 0;
        --heap.visit_epoch_;
        --heap.page_epoch_;
        ClaimedHeap const claimed = heap.claimed_();
        HeapId const self_id = heap_of(heap.self()).expect("a claimed heap has the entry of a heap");
        for (std::uint32_t raw = 0; raw < claimed_window_chunks_(claimed).raw(); ++raw) {
            if (is_guard_chunk(ChunkIndex{raw})) continue;
            AddressWord const first_byte{static_cast<std::uint64_t>(base) + (std::uint64_t{raw} << kChunkShift)};
            for (OwnedChunk const chunk : OwnedChunk::check(heap.chunk_map(), first_byte, base, self_id))
                ChunkPages{heap, chunk}.note_free_frames();
        }
    }

private:
    // Tells the boxes that this slice did the work of so many slices with own calls (the bound of
    // foundation/alloc/RunBox.h).  Such slices come at each whole count of the gap (run_page_slice_).
    static void note_slices(HeapState& heap, std::uint32_t slices) noexcept {
        constexpr std::uint32_t kGap = std::uint32_t{kPageSliceGap};
        std::uint32_t const next = core::wrapping_add(path_of(heap).raw() / kGap, slices);
        heap.run_boxes_().set_next_slice(SlowPath{core::wrapping_mul(next, kGap)});
    }

    // A slice for the purger: it walks until each box is full, and each one has the runs and the pages of
    // the bound.  The chunks and the entries of the bound are for the whole slice.  The boxes go to the
    // purger after the walk, so each one tells if the step goes on after the slice.  When the purger ends
    // during the walk, the boxes stay with the heap, and each later slice makes the call for one of them.
    // A visit has a body of its own, in this function and in the two walks below it.  So a thread that wakes with cold
    // caches reads no line of code for a visit.
    template <bool IsVisit>
    [[nodiscard]] static PageCursor fill_boxes(HeapState& heap, AddressWord base, PageCursor from,
                                               PageSliceBound const& bound, HostPage host) noexcept {
        ClaimedHeap const claimed = heap.claimed_();
        HeapBoxes& boxes = heap.run_boxes_();
        // A visit that finds no run writes no word of the boxes, so a heap with nothing to give back keeps the
        // page of its boxes with no frame.
        auto const start_waits = [&heap, &boxes]() noexcept {
            if (heap.has_open_box_()) return;
            boxes.forget_call();
            boxes.start_wait(path_of(heap));
        };
        if constexpr (!IsVisit) start_waits();
        PageSliceBound left = bound;
        PageCursor rest = from;
        bool has_next = false;
        PlaceList filled{};
        for (BoxPlace const place : BoxPlaces{}) {
            if (boxes.is_open_at(place)) continue;
            left.runs = core::min(bound.runs, kRunsOfBox);
            left.pages = bound.pages;
            FreePages found{};
            rest = walk_chunks<IsVisit>(heap, claimed, base, rest, left, host, found);
            has_next = has_next || found.has_next_;
            if (found.runs().is_empty()) break;
            if constexpr (IsVisit) start_waits();
            boxes.at(place).fill(found);
            mark_runs(heap, place);
            note_open_runs(heap, place);
            found.clear_();
            add_place(filled, place);
            if (!rest.has_rest()) break;
        }
        // The next step of a visit comes with the next flip in any case, so a visit tells the purger of no due page.
        if (!IsVisit && has_next) tell_due_pages_(claimed);
        if (IsVisit && filled.size() == 0) return rest;
        // A walk of the thread that found no run is a slice too.
        note_slices(heap, core::max(core::wrapping_narrow<std::uint32_t>(filled.size()), std::uint32_t{1}));
        RepairCount const now = present_repairs();
        for (BoxPlace const place : filled) {
            boxes.at(place).note_step_rest(rest.has_rest() ? StepRest::more_chunks : StepRest::none);
            if constexpr (IsVisit) {
                hand_box_to_call(heap, place, now);
            } else {
                static_cast<void>(try_offer_box(heap, place, now));
            }
        }
        return rest;
    }

    // Gives a box of a visit to the call that the purger makes behind it.  A chain that still holds the box
    // serves it.
    static void hand_box_to_call(HeapState& heap, BoxPlace place, RepairCount now) noexcept {
        BoxTurns& turns = heap.run_boxes_().at(place).state();
        if (!turns.try_hand_to_call(now)) static_cast<void>(turns.offer(now));
    }

    // The places of the open boxes with a page of the span, and of each open one.
    [[nodiscard]] static PlaceList places_with(HeapBoxes& boxes, PageSpan const& span) noexcept {
        PlaceList places{};
        for (BoxPlace const place : BoxPlaces{})
            if (boxes.is_open_at(place) && boxes.at(place).holds(span)) add_place(places, place);
        return places;
    }
    [[nodiscard]] static PlaceList open_places(HeapBoxes const& boxes) noexcept {
        PlaceList places{};
        for (BoxPlace const place : BoxPlaces{})
            if (boxes.is_open_at(place)) add_place(places, place);
        return places;
    }
    static void add_place(PlaceList& places, BoxPlace place) noexcept {
        static_cast<void>(places.append(place).expect("the list has room for each box of a heap"));
    }

    // The slow path that runs, or the last one before a task boundary (the call of a slow path of
    // foundation/alloc/RunBox.h).
    [[nodiscard]] static SlowPath path_of(HeapState const& heap) noexcept {
        return SlowPath{core::wrapping_narrow<std::uint32_t>(heap.ticks().word())};
    }

    // Takes the boxes at the places back to the heap.  When a call holds one of them, the thread waits for
    // the end of that call alone, and the slow path has spent its call: each box that no call holds comes
    // back first, so no later call gets one.  Complexity: O(1) for each box, and the rest of a call that
    // runs.
    static void take_boxes_back(HeapState& heap, PlaceList const& places) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        RepairCount const now = present_repairs();
        bool const is_in_a_call = cancel_boxes(heap, places, now);
        if (is_in_a_call) static_cast<void>(cancel_boxes(heap, open_places(boxes), now));
        for (BoxPlace const place : places)
            static_cast<void>(take_box_back(heap, place, now));
        if (is_in_a_call) boxes.spend_call(path_of(heap));
    }

    // Takes each open box at the places back that no call holds.  It is true when a call holds one of them.
    [[nodiscard]] static bool cancel_boxes(HeapState& heap, PlaceList const& places, RepairCount now) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        bool is_in_a_call = false;
        for (BoxPlace const place : places) {
            RunBoxWait wait{};
            if (boxes.at(place).state().cancel_or_find_busy(now, wait)) is_in_a_call = true;
        }
        return is_in_a_call;
    }

    // Waits for the end of the call of an open box, when one runs, and notes an answer of the purger, which
    // stays in the box (the late answer of foundation/alloc/RunBox.h).
    [[nodiscard]] static BoxReturn take_box_back(HeapState& heap, BoxPlace place, RepairCount now) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        RunBoxWait wait{};
        BoxReturn const found = boxes.at(place).state().take_back(now, wait);
        if (found == BoxReturn::served) {
            boxes.start_wait(path_of(heap));
            boxes.note_answer_of(place);
            note_boxes(heap);
        }
        return found;
    }

    // The call of the thread for a box that belongs to the heap.
    static void return_box(HeapState& heap, BoxPlace place) noexcept {
        HeapBoxes& boxes = heap.run_boxes_();
        read_answer(heap, place, return_boxed_pages_(heap.claimed_(), boxes.at(place)));
        boxes.spend_call(path_of(heap));
    }

    // Takes the pages of the span out of an open box that no purger holds.  They keep their frames.
    static void remove_pages(HeapState& heap, BoxPlace place, PageSpan const& span) noexcept {
        heap.run_boxes_().at(place).remove_pages(span);
        note_open_runs(heap, place);
        ChunkPages{heap, heap.owned_chunk_(span.chunk)}.note_free_frames();
    }

    // Tells the slow paths of the heap about its boxes, after each change of the runs of an open box and
    // after each other change of the state of a box.
    static void note_open_runs(HeapState& heap, BoxPlace place) noexcept {
        heap.run_boxes_().note_open_runs_of(place);
        note_boxes(heap);
    }
    static void note_boxes(HeapState& heap) noexcept {
        HeapBoxes const& boxes = heap.run_boxes_();
        heap.filled_boxes_ = boxes.filled_boxes();
        heap.open_boxes_ = boxes.open_boxes();
    }

    // Sets the bit of the box in each slab of its runs, before a take can see one of these pages (the box
    // marks of foundation/alloc/Metadata.h).  Complexity: the units of the runs.
    static void mark_runs(HeapState& heap, BoxPlace place) noexcept {
        for (BoxedRun const& run : heap.run_boxes_().at(place).runs())
            ChunkPages{heap, heap.owned_chunk_(run.chunk())}.add_box_mark(place, run);
    }

    // Shows the runs of the box to the purger, or is false when no purger serves the boxes.
    [[nodiscard]] static bool try_offer_box(HeapState& heap, BoxPlace place, RepairCount now) noexcept {
        BoxTurns& turns = heap.run_boxes_().at(place).state();
        if (turns.offer(now) == BoxOffer::is_in_a_chain) return true;
        if (push_run_box_(heap.claimed_(), turns, place)) return true;
        turns.withdraw();
        return false;
    }

    // Writes the answer of the kernel for each run of the box, and ends the runs.  A take can hold a page of
    // them, and that page is in no aged set (the late answer of foundation/alloc/RunBox.h).  No take runs
    // before the end of the runs, so the slabs of them can lose the bit of the box one after the other.
    static void read_answer(HeapState& heap, BoxPlace place, RefusedRuns refused) noexcept {
        std::size_t rank = 0;
        RunBox& box = heap.run_boxes_().at(place);
        for (BoxedRun const& run : box.runs()) {
            OwnedChunk const chunk = heap.owned_chunk_(run.chunk());
            write_answer(heap, chunk, run.first(), run.count(), refused.test(core::Index<kMaxFreeRuns>::mask(rank)));
            ChunkPages{heap, chunk}.remove_box_mark(place, run);
            ++rank;
        }
        box.remove_each_run();
        heap.run_boxes_().note_read_of(place);
        note_boxes(heap);
    }

    // The walk of a slice, which puts the runs that are due into found.  bound loses what the walk used.
    template <bool IsVisit>
    [[nodiscard]] static PageCursor walk_chunks(HeapState& heap, ClaimedHeap const& claimed, AddressWord base,
                                                PageCursor from, PageSliceBound& bound, HostPage host,
                                                FreePages& found) noexcept {
        std::uint32_t const end = core::narrow<std::uint32_t>(claimed_window_chunks_(claimed).raw())
                                      .expect("a window has at most 2^19 chunks");
        HeapId const self_id = heap_of(heap.self()).expect("a claimed heap has the entry of a heap");
        std::uint32_t page = from.page();
        for (std::uint32_t raw = from.chunk().raw(); raw < end; ++raw) {
            ChunkIndex const index{raw};
            if (bound.map_entries == 0 || bound.chunks == 0) return PageCursor{index, page};
            std::uint32_t const passed =
                count_foreign_entries(heap.chunk_map(), base, index, core::min(end - raw, bound.map_entries), self_id);
            if (passed != 0) {
                bound.map_entries -= passed;
                raw += passed - 1;
                page = 0;
                continue;
            }
            --bound.map_entries;
            if constexpr (IsVisit) {
                // The lower half of the heap comes first in the order of the addresses, and a visit of the upper half
                // reads no record of it.
                if (heap.passed_halves_ > 1) {
                    heap.passed_halves_ -= 2;
                    continue;
                }
                if (core::exchange(heap.passed_halves_, std::uint32_t{0}) == 1) page = kPagesPerChunk / 2;
            }
            if (!is_guard_chunk(index)) {
                AddressWord const first_byte{static_cast<std::uint64_t>(base) + (std::uint64_t{raw} << kChunkShift)};
                core::Option<OwnedChunk> owned = OwnedChunk::check(heap.chunk_map(), first_byte, base, self_id);
                if (owned.is_some()) {
                    OwnedChunk const chunk = std::move(owned).expect("the test above found a chunk of the heap");
                    auto const record = heap.chunk_records_.at(ChunkVoucher::chunk_of(chunk));
                    if (record->can_hold_free_frames()) {
                        --bound.chunks;
                        if (page == 0) record->forget_free_frames();
                        page = step_chunk<IsVisit>(heap, claimed, chunk, page, bound, host, found);
                        if (page < kPagesPerChunk) {
                            record->note_free_frames();
                            return PageCursor{index, page};
                        }
                    }
                }
            }
            page = 0;
        }
        return PageCursor{};
    }

    // The entries of the map from the one of a chunk on that do not name the heap, up to the first one that does, and at
    // most count.  In a process with many heaps, nearly each entry of a walk is one of them, so this loop does nothing
    // else.  A guard chunk names no heap.  Complexity: O(n) for the n entries that it passes.
    [[nodiscard]] static std::uint32_t count_foreign_entries(BiasedChunkMap map, AddressWord base, ChunkIndex first,
                                                             std::uint32_t count, HeapId self) noexcept {
        ChunkOwner const own = owner_entry_of(self);
        std::uint64_t address = static_cast<std::uint64_t>(base) + (std::uint64_t{first.raw()} << kChunkShift);
        std::uint32_t passed = 0;
        for (; passed < count && map.owner_of(AddressWord{address}) != own; ++passed)
            address += std::uint64_t{1} << kChunkShift;
        return passed;
    }

    // The bits of the 16 pages of a unit.
    static constexpr std::uint32_t kUnitPages = (std::uint32_t{1} << kPagesPerUnit) - 1;

    // The free pages and the two page sets of one unit, one bit for each page.
    struct UnitPages final {
        std::uint32_t free = 0;
        std::uint32_t aged = 0;
        std::uint32_t clean = 0;
    };

    // The same sets for the pages of a medium slab.
    struct MediumPages final {
        MediumCensus free{};
        PageWords aged{};
        PageWords clean{};
    };

    [[nodiscard]] static UnitIndex unit_at(std::uint32_t unit) noexcept {
        return UnitIndex::check(unit).expect("a unit below the units of a chunk");
    }

    // The pages of one chunk by unit.  A unit that no slab holds has one bit for all its pages in
    // the record of the chunk.  A small slab holds one unit.  A medium slab holds each unit, and
    // it has the record of the unit 0 only.
    class ChunkPages final {
    public:
        ChunkPages(HeapState& heap, OwnedChunk chunk) noexcept
            : heap_{heap}, built_{ChunkVoucher::chunk_of(chunk)}, is_large_{has_role_(heap, built_)} {
            if (is_large_) return;
            with_slab_(kFirstUnit, [this](SlabMeta&, SizeClass size_class) noexcept {
                is_medium_ = slab_kind_of(size_class) == SlabKind::medium;
            });
        }

        [[nodiscard]] bool is_medium() const noexcept { return is_medium_; }

        // The two page sets of a medium slab, and a census of its free pages from the first page of a unit
        // on, which found none yet.  Complexity: the words of the sets.
        [[nodiscard]] MediumPages start_medium(UnitIndex from) const noexcept {
            CRUCIBLE_FATAL_INVARIANT(is_medium_);
            MediumPages pages{};
            with_slab_(kFirstUnit, [&pages, from](SlabMeta& slab, SizeClass size_class) noexcept {
                pages = MediumPages{.free = MediumCensus{size_class, ChunkPageIndex::mask(from.raw() * kPagesPerUnit)},
                                    .aged = slab.medium_pages(PageSet::aged),
                                    .clean = slab.medium_pages(PageSet::clean)};
            });
            return pages;
        }
        // Lets the census go on up to the last page of a unit.  Complexity: the runs of free slots up to it.
        void extend(MediumCensus& census, UnitIndex unit) const noexcept {
            std::uint64_t const end = (unit.raw() + 1) * kPagesPerUnit;
            if (census.has_pages_up_to(end)) return;
            with_slab_(kFirstUnit, [&census, end](SlabMeta& slab, SizeClass) noexcept { census.extend_to(end, slab); });
        }

        // The pages of a unit of another chunk.  Complexity: the census of the pages of a small slab.
        [[nodiscard]] UnitPages read(UnitIndex unit) const noexcept {
            CRUCIBLE_FATAL_INVARIANT(!is_medium_);
            UnitPages pages{};
            if (has_no_slab_(unit)) {
                auto const record = heap_.chunk_records_.at(built_);
                std::uint32_t const bit = std::uint32_t{1} << unit.raw();
                std::uint32_t const free = is_large_ ? static_cast<std::uint32_t>(record->free_units()) : bit;
                pages.free = (free & bit) != 0 ? kUnitPages : 0;
                pages.aged = (static_cast<std::uint32_t>(record->unit_set(PageSet::aged)) & bit) != 0 ? kUnitPages : 0;
                pages.clean =
                    (static_cast<std::uint32_t>(record->unit_set(PageSet::clean)) & bit) != 0 ? kUnitPages : 0;
                return pages;
            }
            with_slab_(unit, [&pages](SlabMeta& slab, SizeClass size_class) noexcept {
                auto const pages_in = [&slab](PageSet set) noexcept {
                    return core::wrapping_narrow<std::uint32_t>(
                        static_cast<std::uint64_t>(slab.page_word(set, SlabKind::small, PageWordIndex::mask(0))));
                };
                pages.free = free_pages_of_small(slab, size_class);
                pages.aged = pages_in(PageSet::aged);
                pages.clean = pages_in(PageSet::clean);
            });
            return pages;
        }

        // Writes a set for the units from first up to end.  change(unit, pages) takes the pages of the unit
        // that are in the set, and it gives the ones that are in the set after the call.  A unit with no slab
        // has one bit, so its pages are all in the set or none.  A medium slab gets each word one time.
        // Complexity: the units, and the words of the set of a medium slab.
        template <class Change>
        void write(PageSet set, std::uint32_t first, std::uint32_t end, Change const& change) noexcept {
            if (is_medium_) {
                with_slab_(kFirstUnit, [set, first, end, &change](SlabMeta& slab, SizeClass) noexcept {
                    PageWords pages = slab.medium_pages(set);
                    for (std::uint32_t unit = first; unit < end; ++unit)
                        pages.set_unit(unit_at(unit), change(unit, pages.of_unit(unit_at(unit))));
                    slab.set_medium_pages(set, pages);
                });
                return;
            }
            for (std::uint32_t unit = first; unit < end; ++unit) {
                if (has_no_slab_(unit_at(unit))) {
                    auto const record = heap_.chunk_records_.at(built_);
                    std::uint32_t const bit = std::uint32_t{1} << unit;
                    auto const units = static_cast<std::uint32_t>(record->unit_set(set));
                    bool const is_in = change(unit, (units & bit) != 0 ? kUnitPages : 0) != 0;
                    record->set_unit_set(set, UnitBits{is_in ? units | bit : units & ~bit});
                    continue;
                }
                with_slab_(unit_at(unit), [set, unit, &change](SlabMeta& slab, SizeClass) noexcept {
                    constexpr PageWordIndex kFirstWord = PageWordIndex::mask(0);
                    auto const pages = static_cast<std::uint64_t>(slab.page_word(set, SlabKind::small, kFirstWord));
                    std::uint32_t const after = change(unit, core::wrapping_narrow<std::uint32_t>(pages));
                    slab.set_page_word(set, SlabKind::small, kFirstWord, PageBits{std::uint64_t{after}});
                });
            }
        }

        // Adds the aged pages of a call to the clean set, for the units from first up to end.  pages_in(unit)
        // gives the pages of the call in the unit, which are all of them in a unit with no slab.  Complexity:
        // as write.
        template <class PagesIn>
        void add_clean(std::uint32_t first, std::uint32_t end, PagesIn const& pages_in) noexcept {
            if (is_medium_) {
                PageWords aged{};
                with_slab_(kFirstUnit,
                           [&aged](SlabMeta& slab, SizeClass) noexcept { aged = slab.medium_pages(PageSet::aged); });
                write(PageSet::clean, first, end,
                      [&aged, &pages_in](std::uint32_t unit, std::uint32_t before) noexcept {
                          return before | (pages_in(unit) & aged.of_unit(unit_at(unit)));
                      });
                return;
            }
            write(PageSet::clean, first, end, [this, &pages_in](std::uint32_t unit, std::uint32_t before) noexcept {
                return before | (pages_in(unit) & aged_of_(unit_at(unit)));
            });
        }

        // The step leaves a page of the chunk that is free and not clean (the page sets of
        // foundation/alloc/Metadata.h).
        void note_free_frames() noexcept { heap_.chunk_records_.at(built_)->note_free_frames(); }

        // Sets the bit of the box in each record with a page of the run (the box marks of
        // foundation/alloc/Metadata.h).  Complexity: the units of the run.
        void add_box_mark(BoxPlace place, BoxedRun const& run) noexcept {
            for_each_owner_(run, [place](auto& record) noexcept {
                record.set_box_marks(with_marks(record.box_marks(), mark_of(place)));
            });
        }
        // Clears the bit of a box whose runs end.  A slab can have started in a unit since the box got the
        // run, so the record of the chunk loses the bit too.  Complexity: the units of the run.
        void remove_box_mark(BoxPlace place, BoxedRun const& run) noexcept {
            auto const remove = [place](auto& record) noexcept {
                record.set_box_marks(without_marks(record.box_marks(), mark_of(place)));
            };
            for_each_owner_(run, remove);
            remove(*heap_.chunk_records_.at(built_));
        }

    private:
        [[nodiscard]] static bool has_role_(HeapState const& heap, ChunkBuilt built) noexcept {
            return heap.chunk_records_.at(built)->role() == ChunkRole::large_runs;
        }
        // The records of the units of a chunk of large runs hold no slab.  A chunk of a medium slab does not ask.
        [[nodiscard]] bool has_no_slab_(UnitIndex unit) const noexcept {
            return is_large_ || ChunkVoucher::slab_of(heap_.chunk_records_, built_, unit).is_none();
        }

        // The aged pages of a unit in a chunk with no medium slab, with no census.  Complexity: O(1).
        [[nodiscard]] std::uint32_t aged_of_(UnitIndex unit) const noexcept {
            if (has_no_slab_(unit)) {
                auto const units = static_cast<std::uint32_t>(heap_.chunk_records_.at(built_)->unit_set(PageSet::aged));
                return (units >> unit.raw() & 1U) != 0 ? kUnitPages : 0;
            }
            std::uint32_t aged = 0;
            with_slab_(unit, [&aged](SlabMeta& slab, SizeClass) noexcept {
                aged = core::wrapping_narrow<std::uint32_t>(
                    static_cast<std::uint64_t>(slab.page_word(PageSet::aged, SlabKind::small, PageWordIndex::mask(0))));
            });
            return aged;
        }

        // Runs body with the record of the slab of the unit and its class.  A record with no class
        // has no page to give, and body does not run.
        template <class Body>
        void with_slab_(UnitIndex unit, Body const& body) const noexcept {
            for (SlabBuilt const slab : ChunkVoucher::slab_of(heap_.chunk_records_, built_, unit)) {
                auto const record = heap_.slab_records_.at(slab);
                for (SizeClass const size_class : record->size_class())
                    body(*record, size_class);
            }
        }

        // Runs body with the record that holds the marks of each unit of the run: the one of the slab of the
        // unit, or the one of the chunk for a unit that no slab holds.  A medium slab holds each unit.
        template <class Body>
        void for_each_owner_(BoxedRun const& run, Body const& body) const noexcept {
            std::size_t const last_unit = (run.first().raw() + run.count() - 1) / kPagesPerUnit;
            for (std::size_t raw = is_medium_ ? 0 : run.first().raw() / kPagesPerUnit;
                 raw <= (is_medium_ ? 0 : last_unit); ++raw) {
                UnitIndex const unit = UnitIndex::mask(raw);
                if (has_no_slab_(unit)) {
                    body(*heap_.chunk_records_.at(built_));
                } else {
                    body(*heap_.slab_records_.at(ChunkVoucher::slab_of(heap_.chunk_records_, built_, unit)
                                                     .expect("the test above found the slab of the unit")));
                }
            }
        }

        HeapState& heap_;
        ChunkBuilt built_;
        bool is_large_ = false;
        bool is_medium_ = false;
    };

    // What a slice reads of a chunk, from the unit of its cursor on and unit after unit.  A medium slab has
    // one bitmap and two sets for all its units, so the census reads the sets one time, at the start, and it
    // goes over each run of free slots one time.  The step alone writes a set of the chunk while a census
    // lives, and only for units that the census gave before.
    class ChunkCensus final {
    public:
        ChunkCensus(ChunkPages const& pages, std::uint32_t from) noexcept : pages_{pages} {
            if (pages.is_medium()) medium_ = pages.start_medium(unit_at(from));
        }

        // The walk of the thread and the walk of a visit each have this body in their loop.
        [[nodiscard, gnu::always_inline]] UnitPages read(UnitIndex unit) noexcept {
            if (!pages_.is_medium()) return pages_.read(unit);
            pages_.extend(medium_.free, unit);
            return UnitPages{.free = medium_.free.of_unit(unit),
                             .aged = medium_.aged.of_unit(unit),
                             .clean = medium_.clean.of_unit(unit)};
        }

    private:
        ChunkPages const& pages_;
        MediumPages medium_{};
    };

    // The pages of a run, from the first byte of its chunk.  An empty run has no page.
    struct PageRun final {
        std::uint32_t first = 0;
        std::uint32_t end = 0;

        [[nodiscard]] bool is_empty() const noexcept { return end == 0; }
        // The pages of the run in a unit.
        [[nodiscard]] std::uint32_t pages_in(std::uint32_t unit) const noexcept {
            std::uint32_t const start = unit * kPagesPerUnit;
            std::uint32_t const low = first > start ? first - start : 0;
            std::uint32_t const high = end < start + kPagesPerUnit ? end - start : kPagesPerUnit;
            return ((std::uint32_t{1} << high) - 1) & ~((std::uint32_t{1} << low) - 1);
        }
    };

    // Gives the runs back in one call, and ends the list.  The pages of a run are then clean, or
    // they leave the aged set when the kernel refused, so the step goes on past them.
    static void give_back(HeapState& heap, ClaimedHeap const& claimed, FreePages& found) noexcept {
        if (found.runs().is_empty()) return;
        os::DecommitRangeSet const refused = return_window_pages_(claimed, found);
        std::size_t rank = 0;
        for (FreeRun const& returned : found.runs()) {
            write_answer(heap, returned.chunk, returned.first, returned.count,
                         refused.test(core::Index<kMaxFreeRuns>::mask(rank)));
            ++rank;
        }
        found.clear_();
    }

    // The pages of one run after its call: the aged ones are clean, or they leave the aged set.  A page that
    // is not aged keeps its state, because a take can have used it after the call.
    static void write_answer(HeapState& heap, OwnedChunk chunk, ChunkPageIndex first_page, std::uint32_t count,
                             bool is_refused) noexcept {
        ChunkPages pages{heap, chunk};
        auto const first = core::wrapping_narrow<std::uint32_t>(first_page.raw());
        PageRun const run{.first = first, .end = first + count};
        std::uint32_t const first_unit = run.first / kPagesPerUnit;
        std::uint32_t const end_unit = (run.end + kPagesPerUnit - 1) / kPagesPerUnit;
        if (is_refused) {
            pages.note_free_frames();
            pages.write(PageSet::aged, first_unit, end_unit, [&run](std::uint32_t unit, std::uint32_t before) noexcept {
                return before & ~run.pages_in(unit);
            });
            return;
        }
        pages.add_clean(first_unit, end_unit, [&run](std::uint32_t unit) noexcept { return run.pages_in(unit); });
    }

    // The pages of a chunk from the cursor on, in the order of the addresses.  A run begins and ends
    // with a page that is due, and it goes on over each slab and over the pages that are clean
    // already.  The result is the page where the next walk goes on, or kPagesPerChunk.  When the
    // slice has no room for a run, the aged pages of the unit of that page and of each later one stay as
    // they were.  A due page before the cursor lies in a box, so it is in no run of this walk.  left is
    // the rest of the bound of the slice.  In a visit, each free page is an aged one, because the heap is at rest
    // (the visits of foundation/alloc/HeapState.h).  The walk of the thread has a body of its own, so it asks
    // nothing about a visit.  Complexity: the census of the units.
    template <bool IsVisit>
    [[nodiscard]] static std::uint32_t step_chunk(HeapState& heap, ClaimedHeap const& claimed, OwnedChunk chunk,
                                                  std::uint32_t from, PageSliceBound& left, HostPage host,
                                                  FreePages& found) noexcept {
        std::uint32_t const from_unit = from / kPagesPerUnit;
        std::uint32_t const before_cursor = (std::uint32_t{1} << (from % kPagesPerUnit)) - 1;
        ChunkPages pages{heap, chunk};
        ChunkCensus census{pages, from_unit};
        std::uint32_t free[kUnitsPerChunk]{};
        // The units before settled have no run that waits, and the units before stored have their aged set.
        std::uint32_t settled = from_unit;
        std::uint32_t stored = from_unit;
        PageRun run{};
        // The free pages of a unit are the aged ones of the next step.  The step writes them when it leaves
        // the chunk, and before it reads an answer of the kernel in the middle of a chunk.  The heap runs no
        // take and no give-back until then, so nothing but such an answer writes the set too.  The unit of
        // the run that finds the list full is not settled at that answer.  Its write comes behind the
        // answer, so a refused page of it stays aged.
        auto const store_settled = [&pages, &free, &settled, &stored]() noexcept {
            pages.write(PageSet::aged, stored, settled,
                        [&free](std::uint32_t unit, std::uint32_t) noexcept { return free[unit]; });
            stored = settled;
        };
        // False when the slice has no room for the run.  The next slice then begins with this run.
        auto const end_run = [&heap, &claimed, chunk, &run, &left, &found, &settled, &store_settled]() noexcept {
            if (run.is_empty()) return true;
            std::uint32_t const count = run.end - run.first;
            if (left.runs == 0 || left.pages < count) {
                settled = core::max(settled, run.first / kPagesPerUnit);
                store_settled();
                return false;
            }
            --left.runs;
            left.pages -= count;
            // Only a step of a test has more runs than one call takes.
            if (found.is_full_()) {
                store_settled();
                give_back(heap, claimed, found);
            }
            found.add_(FreeRun{.chunk = chunk, .first = ChunkPageIndex::mask(run.first), .count = count});
            run = PageRun{};
            return true;
        };
        for (std::uint32_t unit = from_unit; unit < kUnitsPerChunk; ++unit) {
            UnitPages const of_unit = census.read(unit_at(unit));
            // The kernel takes only whole pages of the host.
            UnitPages const sets{.free = host.whole(of_unit.free),
                                 .aged = host.whole(IsVisit ? of_unit.free : of_unit.aged),
                                 .clean = host.whole(of_unit.clean)};
            free[unit] = sets.free;
            // A page that is free for its first step is due at the next one.
            if ((sets.free & ~sets.aged & ~sets.clean) != 0) {
                pages.note_free_frames();
                found.has_next_ = true;
            }
            std::uint32_t const free_ahead = unit == from_unit ? sets.free & ~before_cursor : sets.free;
            std::uint32_t const due = free_ahead & sets.aged & ~sets.clean;
            std::uint32_t const bridge = free_ahead & sets.clean;
            // Each turn takes the pages from page on that are alike.
            for (std::uint32_t page = 0; page < kPagesPerUnit;) {
                std::uint32_t const at = unit * kPagesPerUnit + page;
                if (((due >> page) & 1U) != 0) {
                    page += core::wrapping_narrow<std::uint32_t>(core::countr_one(due >> page));
                    run = PageRun{.first = run.is_empty() ? at : run.first, .end = unit * kPagesPerUnit + page};
                } else if (((bridge >> page) & 1U) != 0) {
                    page += core::wrapping_narrow<std::uint32_t>(core::countr_one(bridge >> page));
                } else {
                    if (!end_run()) return run.first;
                    std::uint32_t const others = (due | bridge) >> page | std::uint32_t{1} << (kPagesPerUnit - page);
                    page += core::wrapping_narrow<std::uint32_t>(core::countr_zero(others));
                }
            }
            settled = core::max(settled, run.is_empty() ? unit + 1 : run.first / kPagesPerUnit);
        }
        if (!end_run()) return run.first;
        settled = kUnitsPerChunk;
        store_settled();
        return kPagesPerChunk;
    }
};

}  // namespace detail

PageCursor HeapState::step_pages_(PageCursor from, PageSliceBound bound, HostPage host) noexcept {
    detail::PageStepDoor::empty_boxes(*this);
    return detail::PageStepDoor::run_slice(*this, front_.window_base_, from, bound, host, PageReturn::by_owner);
}

BoxMarks HeapState::settle_boxes_(PageSpan const& pages, PageSpan const& around) noexcept {
    return detail::PageStepDoor::settle_boxes(*this, pages, around);
}

void HeapState::clear_boxes_of_chunk_(ChunkIndex chunk) noexcept {
    detail::PageStepDoor::clear_boxes_of_chunk(*this, chunk);
}

OwnedChunk HeapState::owned_chunk_(ChunkIndex chunk) const noexcept {
    AddressWord const base = front_.window_base_;
    AddressWord const first_byte{static_cast<std::uint64_t>(base) + (std::uint64_t{chunk.raw()} << kChunkShift)};
    return OwnedChunk::check(chunk_map(), first_byte, base,
                             heap_of(self()).expect("a claimed heap has the entry of a heap"))
        .expect("the heap owns each chunk of its boxes");
}

void HeapState::empty_boxes_() noexcept { detail::PageStepDoor::empty_boxes(*this); }

VisitEnd HeapState::visit_at_rest_(std::uint32_t epoch, VisitReach reach) noexcept {
    // A chunk has two halves, so as many halves as the heap has chunks are the lower half of the heap.
    std::uint32_t const passed_halves = reach == VisitReach::upper_half ? front_.owned_chunks_ : 0;
    return detail::PageStepDoor::visit(*this, front_.window_base_, epoch, passed_halves);
}

void HeapState::wait_for_visit_() noexcept {
    if (gate_.take_back()) return;
    detail::RunBoxWait wait{};
    while (gate_.is_closed()) {
        // The step also makes the repair of a child of a fork, and the second call ends a seal that another
        // thread of the child put on this heap.  Each of the two forgets a visit of the parent.
        static_cast<void>(wait());
        detail::keep_sealed_caller_();
    }
}

void HeapState::forget_visit_after_fork_() noexcept {
    if (gate_.forget_recall_after_fork()) detail::PageStepDoor::forget_visit(*this, front_.window_base_);
}

void HeapState::run_page_slice_(HeapPace pace) noexcept {
    std::uint32_t const epoch = alloc_root_.asked_epoch(claimed_());
    PageReturn way = pace == HeapPace::slow ? PageReturn::by_purger : PageReturn::by_owner;
    bool can_walk = true;
    bool can_start = true;
    if (has_open_box_()) [[unlikely]] {
        // A step starts when each answer of the step before it is there.  Its first walk reads them.
        if (way == PageReturn::by_owner) {
            can_walk = detail::PageStepDoor::can_walk_with_own_calls(*this);
        } else {
            core::Option<PageReturn> chosen = detail::PageStepDoor::choose_way_beside_boxes(*this);
            can_walk = chosen.is_some();
            way = std::move(chosen).value_or(way);
        }
        can_start = can_walk && !has_open_box_();
    }
    bool const is_start = can_start && !page_cursor_.has_rest() && epoch != page_epoch_;
    if (is_start) page_epoch_ = epoch;
    if (is_start || (can_walk && page_cursor_.has_rest())) {
        bool const has_call = os::has_call_for_ranges();
        PageSliceBound const& of_slow = has_call ? kPageSlice : kSplitPageSlice;
        PageSliceBound const& of_busy = has_call ? kBusyPageSlice : kSingleRunSlice;
        PageSliceBound const& bound = pace >= HeapPace::alone ? of_slow : of_busy;
        page_cursor_ = detail::PageStepDoor::run_slice(*this, front_.window_base_, page_cursor_, bound,
                                                       HostPage{os::host_page_bytes()}, way);
    }
    // Each gap divides the next larger one, so an event of a small gap passes no turn of
    // a larger one.  The turns of a drain depend on the count of the slow paths alone,
    // also when a flip starts a step in the middle of a drain (the ticks).
    std::uint64_t const larger_gap = drain_class_ != kNoDrain ? kDrainSliceGap : kIdleBinPeriod;
    // The heap saw the flip of a different epoch already, so no look starts its step.  While a box has runs
    // with no answer, each slice looks for it, and it offers a box again that came back.
    bool const has_more = page_cursor_.has_rest() || page_epoch_ != epoch || has_open_box_();
    std::uint64_t const gap = has_more ? kPageSliceGap : larger_gap;
    set_next_event_(HeapTick{(front_.ticks().word() / gap + 1) * gap});
}

}  // namespace foundation::alloc
