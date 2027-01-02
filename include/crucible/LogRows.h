#pragma once

// The rows of one buffer of the metadata log (crucible/MetaLog.h): a ring of positions whose
// memory follows its use.
//
// The positions of the rows count up and never wrap.  A run of SegmentRows positions is a
// turn, and each live turn stands in a segment of the memory (SegmentTurns of
// foundation/alloc/SegmentTurns.h).  The writer takes the lowest free segment with pages, so
// a log whose reader keeps up uses the same few segments again and again.  A segment that no
// turn needs gives its pages back.
//
// The memory is one reservation of address space (ReservedRing of
// foundation/alloc/ReservedRing.h) of two times the capacity.  The live turns take at most the
// segments of the capacity, and kSpareSegments more can have pages for the next ones.  In a
// buffer with a provisioner, the segments past these are the late ones, which a writer takes when
// no other segment is ready.  In each other buffer they have no page.
//
// Threads
//   The writer calls try_put and prefetch, and holds the Cursor.  The releaser calls
//   leave_turns, provide_step and give_back_step, and it is one thread.  A reader reads the
//   rows that the writer published and the releaser did not release.  The owner of the buffer
//   publishes the two counters, so it holds the order of the threads:
//     - It publishes the head after try_put.
//     - It calls leave_turns before it publishes the release.
//
// Residency and the hot path
//   A row is written with no call of the kernel.  When no free segment has pages, the writer
//   takes one without, and each first write of a page there takes a fault: a stay in the
//   kernel of about 3 microseconds.  A call for many pages at one time would cost less in all,
//   but it would stop the writer for some hundred microseconds.  The rule of the hot path
//   forbids a wait that can block.  The buffer takes this exception for determinism.  A buffer
//   that refuses a row when its pages are late would make two runs of one program record and
//   compile different iterations.  This one refuses a row only at its capacity, which follows
//   from the budget alone.  cold_takes() counts such segments, so a report shows the cost.
//
// Lines
//   The writer takes the same few segments again and again, some hundred microseconds after the
//   readers read them.  When the readers run in another L3 group, their caches still hold the
//   lines, and the kernel leaves the lines of a new segment in the cache of the releaser in the same
//   way.  A write of such a line costs more than one of a line from the memory.  In the fastest loop
//   of ops of a Python program, an op takes 4,300 cycles then, and 3,680 with the lines in the memory
//   (EPYC 9754).  So the releaser writes the lines of a segment out before it makes the segment ready
//   (SegmentLines::in_memory).  It takes 30 us for a segment of 704 KiB, and the writer pays nothing.
//
//   In one L3 group, the lines stay (SegmentLines::in_caches).  The writer finds them in the shared
//   cache, and that is the fastest case.
//
//   The other cure is a longer way between two uses of a segment, until the lines leave the L3 of the
//   readers alone.  That needs 32 ready segments for an L3 of 16 MiB, 22 MiB of pages, and the gain is
//   the same.  With 16 segments in turn, an op takes 4,010 cycles.
//
// Memory nodes
//   The whole range is bound to one memory node, the one of the thread that maps the buffer.  So a
//   page that the releaser makes ready comes from that node too, and not from the node of the releaser.
//   A range with no node of its own also gets far pages while the kernel frees memory on the near node
//   (kMemoryPolicyPreferredMany of foundation/os/MemoryPolicyWords.h).
//
//   The writer leaves its node with its CPU at each turn (note_writer), and the releaser looks at it at
//   the end of each turn.  When the writer stayed on another node for kHomeTurns turns, the releaser
//   binds the range to that node (bind_to).  The releaser counts the turns, so a row and a turn of the
//   writer pay nothing for it.  The segments that have pages stay where they are, and the writer takes
//   them again until a rest gives their pages back.
//
//   The ring gives its small pages and its huge pages the policy of their kind (place_ring_ of
//   foundation/alloc/ReservedRing.h).  So a segment that finds no huge page on the node gets small
//   pages, and no huge page of another node.
//
//   A call of the bind takes the lock of the address space, and a page fault of any thread waits for
//   it: 95 us in the longest case of a writer that takes its own faults, for the call of the whole
//   range.  A writer with ready segments takes no fault, so no row of it waits.

#include <fixy/Core.h>
#include <fixy/os/ThpMode.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/alloc/ReservedRing.h>
#include <foundation/alloc/SegmentTurns.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/CacheLines.h>
#include <foundation/os/Errno.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Vdso.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

// The pages that a log asks for.
//   small   pages of the size of the host, with no advice for huge ones
//   huge    the advice for huge pages on the segments that only the provisioner fills
enum class LogPages : uint8_t {
    small,
    huge,
};

// The pages of a log for the setting of the host, or for a host that gives none.  The thread of
// the provisioner also gives the records back to the producer.  A fault that waits some hundred
// milliseconds for a compaction would stop both, the log would fill up, and it would refuse
// records.  So a log takes huge pages only where no fault with the advice waits.
[[nodiscard]] constexpr LogPages
log_pages_of(::fixy::Result<::fixy::pages::ThpDefrag, ::foundation::os::Errno> const& defrag) noexcept {
    return defrag.match(
        [](::fixy::pages::ThpDefrag setting) noexcept {
            return ::fixy::pages::waits_for_compaction_with_advice(setting) ? LogPages::small : LogPages::huge;
        },
        [](::foundation::os::Errno) noexcept { return LogPages::small; });
}

// Where the lines of a segment are when it becomes ready for the writer.  The thread of the releaser
// asks for the place of the writer and names one (the lines of LogRows.h).
enum class SegmentLines : uint8_t {
    // The caches can hold them, for a writer in the L3 group of the releaser and its readers.
    in_caches,
    // The releaser writes them out, for a writer in another L3 group.
    in_memory,
};

}  // namespace crucible

namespace crucible::detail {

using ::foundation::algebra::lattices::CpuIndex;
using ::foundation::alloc::TakeOrder;
using ::foundation::os::NumaNodeId;

// MostRun is the largest run of one write, and MostRows the largest capacity of the type.  Order tells
// which segment with pages the writer takes (TakeOrder).
template <class T, uint64_t SegmentRows, uint64_t MostRun, uint64_t MostRows, TakeOrder Order = TakeOrder::lowest>
class LogRows final {
    static_assert(MostRows % SegmentRows == 0 && MostRun <= MostRows);

public:
    // The last rows of a turn in which the writer prepares its step into the next one, and the slots
    // there that it asks for: the rows of one usual op (stop_in_turn_).
    static constexpr uint64_t kApproachRows = ::fixy::min(uint64_t{64}, SegmentRows / 4);
    static constexpr uint64_t kApproachSlots = 4;
    // The turns on one memory node after which the node is the home of the writer (writer_home).  The
    // provisioner holds 16 ready segments or more, and a bind moves no page of them.  So the writer fills
    // old pages in its first turns on a node, and a bind before the end of 8 turns gives it nothing.  A
    // thread that goes back and forth in less than 8 turns causes no bind, and each other one causes at
    // most one bind in 8 turns.
    static constexpr uint64_t kHomeTurns = 8;
    // The parts of a segment that a step makes one after the other, and the pages of each part that it
    // makes with stores before its call of the kernel (the lock of the address space of
    // foundation/alloc/ReservedRing.h).  A thread that waits for that lock needs the time of the stores to
    // wake and to take it.  With 15 us, such a thread got the lock only sometimes, and with 30 us nearly
    // each time.  Ten faults take about 30 us (EPYC 9754).  A thread that needs longer gets the lock in a
    // later part, or from the kernel after 4 ms.
    static constexpr uint64_t kFillParts = 4;
    static constexpr uint64_t kStoredPages = 10;

    // The facts of a buffer of capacity rows as a part that holds rows (foundation/alloc/PlaceFacts.h).
    // The ring has as many rows again, and their segments can keep pages for the next turns.  A full
    // buffer refuses a run, and the writer still has it.
    using value_type = T;
    using place_size = ::fixy::ElementCount;
    [[nodiscard]] static constexpr ::foundation::alloc::PlaceFacts
    place_facts_of(::fixy::ElementCount capacity) noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = capacity,
            .kept_empty = capacity,
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;

    // The most memory of such a buffer: the range of its ring, and the table of its turns.
    [[nodiscard]] static constexpr ::foundation::alloc::MemoryBound
    most_memory_of_capacity(::fixy::ElementCount capacity) noexcept {
        ::fixy::ElementCount const rows{::fixy::strict_mul(capacity.raw(), std::size_t{2})};
        return ::foundation::alloc::MemoryBound{
            .heap = Turns::most_table_bytes(::fixy::ElementCount{capacity.raw() / SegmentRows}),
            .own_pages = ::foundation::alloc::most_ring_bytes<T>(rows)};
    }

    using Run = ::foundation::alloc::RingRun<T, MostRun>;
    // The ring has room for two times the live turns, so as many segments are the most.
    using Turns = ::foundation::alloc::SegmentTurns<2 * (MostRows / SegmentRows), Order>;
    using Segment = typename Turns::Segment;

    // The place of the writer: the position past the last turn that it entered, and the
    // distance from a position of that turn to its slot in the ring, modulo 2^64.  A run that
    // ends at stop or before it lies in that turn, and the buffer has room for it.  So the
    // usual write tests one position for the two facts.
    struct Cursor {
        uint64_t entered_end = 0;
        uint64_t to_slot = 0;
        uint64_t stop = 0;
    };

    using Ring = ::foundation::alloc::ReservedRing<T, LogRows, MostRun>;

    // The address space of one buffer, which no buffer holds yet.
    class MappedRows final {
    private:
        friend class LogRows;

        MappedRows(uint64_t capacity, ::fixy::Option<::foundation::alloc::RingSegments> small, uint64_t bound,
                   Ring ring) noexcept
            : capacity_{capacity}, small_{small}, bound_{bound}, ring_{std::move(ring)} {}

        uint64_t capacity_;
        ::fixy::Option<::foundation::alloc::RingSegments> small_;
        // The first value of Keeper::bound.
        uint64_t bound_;
        Ring ring_;
    };

    // Reserves the address space of a buffer of capacity rows, a power of two from MostRun up to
    // MostRows, with two turns or more.  No page has a frame.  It gives the error number of a host that
    // refuses.  The pages come from the memory node of the calling thread (the memory nodes), or from the
    // one of their first write on a host that names no node.
    //
    // With a count of small segments, the buffer has a provisioner:
    //   - With LogPages::huge, the segments past the small ones that the provisioner fills can take
    //     huge pages (ReservedRing).  The small ones hold the rows of a program at rest, so its huge
    //     pages go back.
    //   - The other half of the address space holds the late segments, which take small pages.  A
    //     writer that finds no ready segment writes there (SegmentTurns), so its faults are short.
    [[nodiscard]] static ::fixy::Result<MappedRows, ::foundation::os::Errno>
    try_map(::foundation::effects::Alloc allocation, uint64_t capacity,
            ::fixy::Option<::foundation::alloc::RingSegments> small = ::fixy::none,
            LogPages pages = LogPages::small) noexcept {
        uint64_t bound = kNoNode;
        ::foundation::os::Placement placement = ::foundation::os::Placement::first_touch();
        for (NumaNodeId const here : ::foundation::os::current_node().ok()) {
            bound = here.raw();
            placement = ::foundation::os::Placement::on_node(here);
        }
        return ::foundation::alloc::mint_reserved_ring<T, LogRows, MostRun>(
                   allocation, records_of_(2 * capacity), records_of_(SegmentRows),
                   pages == LogPages::huge ? huge_segments_(capacity, small) : ::fixy::none, placement)
            .map([capacity, small, bound](Ring ring) noexcept {
                return MappedRows{capacity, small, bound, std::move(ring)};
            });
    }

    LogRows(::foundation::effects::Alloc allocation, MappedRows mapped) noexcept
        : capacity_{mapped.capacity_},
          ring_{std::move(mapped.ring_)},
          turns_{allocation,
                 ::foundation::core::mint_power_of_two<::foundation::alloc::LiveTurnsTag>(capacity_ / SegmentRows)
                     .expect("the count of the live turns is a power of two"),
                 mapped.small_.is_some() ? late_segments_(capacity_) : 0},
          keeper_{.bound = mapped.bound_} {}

    [[nodiscard]] uint64_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] uint64_t cold_takes() const noexcept { return cold_takes_.load_acquire(); }
    [[nodiscard]] std::size_t ready_segments() const noexcept { return turns_.ready_count(); }
    // The count of the segments that became ready with their lines in the memory (SegmentLines), for a
    // report.
    [[nodiscard]] uint64_t evicted_segments() const noexcept { return evicted_segments_.load_acquire(); }

    // The cursor of a writer that starts at the position start.
    [[nodiscard]] static Cursor cursor_at(uint64_t start) noexcept {
        return Cursor{.entered_end = start / SegmentRows * SegmentRows, .to_slot = 0};
    }

    // True when the buffer has room for a run that ends at the position end.  Only the writer takes
    // room, and the releaser only frees more.  So the answer true stays true until the next write, and
    // the write of that run cannot fail.  read_oldest is the one of try_put.  A run up to the stop of
    // the cursor takes one compare.  O(1).
    template <class ReadOldest>
        requires ::foundation::linear::LentNothrowCallTo<uint64_t, ReadOldest const&>
    [[nodiscard]] CRUCIBLE_INLINE bool has_room(Cursor const& cursor, uint64_t end,
                                                ReadOldest const& read_oldest) const noexcept {
        if (end <= cursor.stop) [[likely]]
            return true;
        return end - ::foundation::linear::call_lent(read_oldest) <= capacity_;
    }

    // Writes the run at the position head, or gives false when the buffer has no room for it.
    // read_oldest gives the position of the oldest row that the buffer must keep.  An older
    // value only refuses more.  A run up to the stop of the cursor takes one compare and the
    // copy, and it reads no counter of the releaser.
    template <uint64_t Most, class ReadOldest>
        requires(Most <= MostRun) && ::foundation::linear::LentNothrowCallTo<uint64_t, ReadOldest const&>
    [[nodiscard]] CRUCIBLE_INLINE bool try_put(Cursor& cursor, uint64_t head,
                                               ::foundation::alloc::RingRun<T, Most> const& run,
                                               ReadOldest const& read_oldest) noexcept {
        if (!has_room(cursor, head + run.view().size(), read_oldest)) [[unlikely]]
            return false;
        put(cursor, head, run, read_oldest);
        return true;
    }

    // Writes the run at the position head, for a writer that asked for its room before (has_room).  A
    // run with no room ends the process.
    template <uint64_t Most, class ReadOldest>
        requires(Most <= MostRun) && ::foundation::linear::LentNothrowCallTo<uint64_t, ReadOldest const&>
    CRUCIBLE_INLINE void put(Cursor& cursor, uint64_t head, ::foundation::alloc::RingRun<T, Most> const& run,
                             ReadOldest const& read_oldest) noexcept {
        uint64_t const end = head + run.view().size();
        if (end > cursor.stop) [[unlikely]] {
            uint64_t const oldest = ::foundation::linear::call_lent(read_oldest);
            CRUCIBLE_FATAL_INVARIANT(end - oldest <= capacity_);
            bool const is_across = end > cursor.entered_end;
            if (is_across) {
                // A run of one row does not cross a border: it starts at one.
                if constexpr (MostRun == 1) {
                    enter_next_turn(*this, cursor);
                } else {
                    put_across_(cursor, head, run.view());
                }
            }
            cursor.stop = ::fixy::min(stop_in_turn_(cursor, end), oldest + capacity_);
            if (is_across && MostRun != 1) return;
        }
        // The run lies in the turn of the cursor, so its slots lie in one segment of the ring.
        ring_.put_run_inside(head + cursor.to_slot, run);
    }

    // The step of the writer into the next turn.  A segment without pages counts as a cold
    // take.  It runs one time for each turn, so the owner of the buffer gives a function
    // enter_next_turn with this call as its body, in a source file.
    void enter(Cursor& cursor) noexcept {
        typename Turns::Entered const entered = turns_.enter(cursor.entered_end / SegmentRows);
        if (!entered.has_pages) static_cast<void>(cold_takes_.fetch_add_acq_rel(1));
        cursor.to_slot = uint64_t{entered.segment.raw()} * SegmentRows - cursor.entered_end;
        cursor.entered_end += SegmentRows;
    }

    // Keeps the CPU and the memory node of the calling thread, the writer, for the releaser
    // (writer_cpu, writer_home).  The owner of the buffer calls it beside enter, one time for each turn.
    // Complexity: one call of the vDSO, or one system call on aarch64, whose vDSO does not give the CPU.
    void note_writer() noexcept {
        ::foundation::os::read_current_cpu_place().match(
            [this](::foundation::os::CpuPlace here) noexcept { note_writer_at(here); },
            [](::foundation::os::Errno) noexcept {});
    }

    // The same for a writer at the place here.  One store.
    void note_writer_at(::foundation::os::CpuPlace here) noexcept {
        writer_.store_release(::fixy::bit_cast<uint64_t>(here));
    }

    // The CPU of the writer at its last note, or none before the first one.  Any thread can read it.
    // Linux can move the writer at each moment, so the number is a hint.  An old or a wrong one costs
    // time, and it changes no row.
    [[nodiscard]] ::fixy::Option<CpuIndex> writer_cpu() const noexcept {
        uint64_t const place = writer_.load_acquire();
        return place == kNoPlace ? ::fixy::none
                                 : ::fixy::some(CpuIndex{::fixy::bit_cast<::foundation::os::CpuPlace>(place).cpu});
    }

    // The memory node of the writer, when the releaser saw it there at the end of each turn for
    // kHomeTurns turns up to the position released.  None for a writer with no such node.  It is a hint,
    // as writer_cpu is.  Only the thread of the releaser calls it.  O(1).
    [[nodiscard]] ::fixy::Option<NumaNodeId> writer_home(uint64_t released) const noexcept {
        if (released - keeper_.since < kHomeTurns * SegmentRows) return ::fixy::none;
        return NumaNodeId::check(keeper_.seen);
    }

    // Binds the range to the node for each page that gets a frame later (the memory nodes).  A host that
    // refuses the bind keeps its placement, and the releaser asks again only for the next node.  Only the
    // thread of the releaser calls it, and it can run beside the writer.  Complexity: one compare, and for
    // another node one call of the kernel, and two more with huge pages.
    void bind_to(NumaNodeId node) noexcept {
        if (node.raw() == keeper_.bound) return;
        keeper_.bound = node.raw();
        static_cast<void>(ring_.bind_range(::foundation::os::Placement::on_node(node)));
    }

    // Asks the cache for the slot of the next write.  For the position past the turn of the
    // cursor it asks for a slot of the next segment in the memory, which can be another one than
    // the next turn takes.  That costs one hint for nothing in each turn, and a test here would
    // cost each write more.
    CRUCIBLE_INLINE void prefetch(Cursor const& cursor, uint64_t position) const noexcept {
        ring_.template prefetch_slot<::fixy::PrefetchAccess::read>(position + cursor.to_slot);
    }

    // The row at a live position.
    [[nodiscard]] T const& at(uint64_t position) const noexcept { return ring_.at(slot_of_(position)); }

    // Calls visit with each part of the count live rows from start on, in order.  A part goes on
    // while the next turn stands in the next segment of the memory.  A writer takes the lowest
    // free segment, so a long run is often one part.  A copy of one long part can store past the
    // caches, and a copy of a segment does not.
    template <class Visit>
        requires ::foundation::linear::LentNothrowCallTo<void, Visit&, ::fixy::View<T const>>
    void visit_parts(uint64_t start, uint64_t count, Visit&& visit) const noexcept {
        static_cast<void>(walk_parts(start, count, [&visit](::fixy::View<T const> part) noexcept {
            ::foundation::linear::call_lent(visit, part);
            return true;
        }));
    }

    // The same walk, which ends at the first part for which visit gives false.  True when visit gave
    // true for each part.
    template <class Visit>
        requires ::foundation::linear::LentNothrowCallTo<bool, Visit&, ::fixy::View<T const>>
    [[nodiscard]] bool walk_parts(uint64_t start, uint64_t count, Visit&& visit) const noexcept {
        uint64_t const end = start + count;
        while (start < end) {
            uint64_t const slot = slot_of_(start);
            uint64_t next = ::fixy::min(end, (start / SegmentRows + 1) * SegmentRows);
            while (next < end && slot_of_(next) == slot + (next - start))
                next = ::fixy::min(end, next + SegmentRows);
            // Each slot of the part is a slot of a segment, so the part does not pass the end of the ring.
            auto const window = ring_.window_parts(slot, next - start);
            if (!::foundation::linear::call_lent(visit, window.at(::fixy::index<0>()))) return false;
            start = next;
        }
        return true;
    }

    [[nodiscard]] bool holds(T const& row) const noexcept { return ring_.holds(row); }

    // The end of each turn whose last row lies before released, from the release tail on.  The
    // releaser publishes released only after the call.
    void leave_turns(uint64_t tail, uint64_t released, SegmentLines lines = SegmentLines::in_caches) noexcept {
        for (uint64_t turn = tail / SegmentRows; (turn + 1) * SegmentRows <= released; ++turn) {
            if (lines == SegmentLines::in_memory) write_out_(turns_.segment_of(turn));
            turns_.leave(turn);
            look_at_writer_((turn + 1) * SegmentRows);
        }
    }

    // The end of each turn from the one of tail up to the one of the cursor, for a buffer whose
    // writer and releaser are one thread.  The writer wrote each row before head, so the turn of
    // head can lack pages.  The next write enters a turn again.
    void leave_each_turn(Cursor& cursor, uint64_t tail, uint64_t head) noexcept {
        leave_turns(tail, head);
        if (cursor.entered_end > head) turns_.leave_unfilled(head / SegmentRows);
        cursor = Cursor{};
        // The positions start again at zero.
        keeper_.since = 0;
    }

    // One step toward lead free segments with pages: makes the pages of one segment resident.
    // False when no work is left, or when the kernel made no page.  A refusal with an Errno adds
    // one to refusals.  A kernel below 5.14 has no such call and adds nothing.
    // The segments from the position first on come before the lower ones.  The kernel fills a new page
    // in the caches of the calling thread, so lines counts for a new segment too.
    template <class Count>
    [[nodiscard]] bool provide_step(std::size_t lead, Count& refusals, ::foundation::alloc::RingSegments first,
                                    SegmentLines lines = SegmentLines::in_caches) noexcept {
        auto const fill = [this, &refusals, lines](Segment segment) noexcept {
            if (!make_pages_(segment, refusals)) return false;
            note_pages_(segment);
            if (lines == SegmentLines::in_memory) write_out_(segment);
            return true;
        };
        return turns_.provide_one(lead, fill, first.raw());
    }

    // True when the kernel gave small pages to the last segment that could take a huge one, or when
    // no segment can.  A step then takes about 0.4 ms for a segment, and a writer with no pause
    // fills a segment in about 0.1 ms.  Only the thread of the steps calls it.
    [[nodiscard]] bool has_small_pages() const noexcept {
        return keeper_.got == GotPages::small || !ring_.takes_huge_pages();
    }

    // One step toward keep free segments with pages: gives the pages of the highest ready segment
    // back, or of each segment of its unit of 2 MiB.  False when no work is left, or when the kernel
    // refused.
    //
    // The unit of a huge page goes back in one call with each segment in it, and it can take a huge
    // page again.  The first and the last of these segments can also have pages in the unit beside
    // it.  They are cold after the call, so no later step names them, and their other pages go back in
    // the same step.  When a segment of the unit holds live rows, only the highest ready one goes back,
    // and each cold one, which can hold a part of the huge page.
    [[nodiscard]] bool give_back_step(std::size_t keep) noexcept {
        if (turns_.ready_count() <= keep) return false;
        for (Segment const highest : turns_.highest_ready()) {
            auto const give = [this](Segment segment) noexcept {
                return ring_.decommit_segment(segment.raw()).is_ok();
            };
            for (::foundation::alloc::HugeUnit const unit : ring_.unit_of(highest.raw())) {
                bool const leaves_enough = turns_.ready_count() >= keep + (unit.end - unit.first);
                auto const give_unit = [this, &unit, &give]() noexcept {
                    if (ring_.decommit_unit(unit).is_err()) return false;
                    for (uint64_t const outer : ::fixy::FixedArray<uint64_t, 2>{unit.first, unit.end - 1})
                        static_cast<void>(give(Segment::check(outer).expect("a segment of the unit")));
                    return true;
                };
                if (leaves_enough && turns_.give_back_range(unit.first, unit.end, give_unit)) return true;
                turns_.give_back_cold(unit.first, unit.end, give);
            }
            return turns_.give_back(highest, give);
        }
        return false;
    }

private:
    [[nodiscard]] static constexpr uint64_t provided_segments_(uint64_t capacity) noexcept {
        return Turns::provided_for(capacity / SegmentRows);
    }
    [[nodiscard]] static constexpr uint64_t late_segments_(uint64_t capacity) noexcept {
        return 2 * (capacity / SegmentRows) - provided_segments_(capacity);
    }
    [[nodiscard]] static ::fixy::Option<::foundation::alloc::HugeSegments>
    huge_segments_(uint64_t capacity, ::fixy::Option<::foundation::alloc::RingSegments> small) noexcept {
        CRUCIBLE_FATAL_INVARIANT(capacity >= 2 * SegmentRows);
        for (::foundation::alloc::RingSegments const first : small)
            return ::fixy::some(::foundation::alloc::HugeSegments{
                .first = first, .end = ::foundation::alloc::RingSegments{provided_segments_(capacity)}});
        return ::fixy::none;
    }

    // The next stop of a writer with a run that ends at end, for a buffer with room.  The first stop
    // of a turn comes before its last kApproachRows rows.  There the writer does the part of its next
    // step that needs no free segment: it asks the cache for the lines of the step and for the first
    // slots of the next segment.  Other threads wrote these lines last, so one op with the whole step
    // would wait for each of them.  The hint changes no row and no segment.  Complexity: O(1), two
    // times in each turn.
    [[nodiscard]] CRUCIBLE_NOINLINE uint64_t stop_in_turn_(Cursor const& cursor, uint64_t end) noexcept {
        uint64_t const approach = cursor.entered_end - kApproachRows;
        if (end <= approach) return approach;
        // A full buffer makes each run stop here, and one approach in a turn is enough.
        if (approached_end_ != cursor.entered_end) {
            approached_end_ = cursor.entered_end;
            for (Segment const next : turns_.prepare_enter(cursor.entered_end / SegmentRows))
                for (uint64_t row = 0; row < ::fixy::min(kApproachSlots, SegmentRows); ++row)
                    ring_.template prefetch_slot<::fixy::PrefetchAccess::write>(uint64_t{next.raw()} * SegmentRows
                                                                                + row);
        }
        return cursor.entered_end;
    }

    // Makes the pages of a segment that the calling thread took, part after part.  True when each page
    // stands.  A refusal with an Errno adds one to refusals, and it ends the work on the segment.
    template <class Count>
    [[nodiscard]] bool make_pages_(Segment segment, Count& refusals) noexcept {
        for (uint64_t part = 0; part < kFillParts; ++part) {
            bool const is_made = ring_.fill_segment_part(segment.raw(), part, kFillParts, kStoredPages)
                                     .match(
                                         [](::foundation::os::PopulateKind kind) noexcept {
                                             return kind != ::foundation::os::PopulateKind::deferred;
                                         },
                                         [&refusals](::foundation::os::Errno /*refusal*/) noexcept {
                                             static_cast<void>(refusals.bump());
                                             return false;
                                         });
            if (!is_made) return false;
        }
        return true;
    }

    // One look of the releaser at the node of the writer, at the end of the turn that ends at position.
    // A node past the base counts as a node of its own, and it is no home.  One load and one compare.
    void look_at_writer_(uint64_t position) noexcept {
        uint64_t const node = ::fixy::bit_cast<::foundation::os::CpuPlace>(writer_.load_acquire()).node;
        if (node == keeper_.seen) return;
        keeper_.seen = node;
        keeper_.since = position;
    }

    // Writes the lines of a segment out of the caches that the calling thread, the releaser, owns.
    void write_out_(Segment segment) noexcept {
        ring_.evict_segment(segment.raw(), evictor_);
        static_cast<void>(evicted_segments_.fetch_add_acq_rel(1));
    }

    // Keeps the answer of the kernel about the pages of a segment that got its first ones.  A segment
    // that had pages before tells nothing: the kernel can keep the table of small pages of its unit.
    void note_pages_(Segment segment) noexcept {
        if (segment.raw() < keeper_.fresh) return;
        keeper_.fresh = segment.raw() + 1;
        for (bool const is_huge : ring_.has_huge_page(segment.raw()))
            keeper_.got = is_huge ? GotPages::huge : GotPages::small;
    }

    [[nodiscard]] static ::foundation::alloc::RingRecords records_of_(uint64_t count) noexcept {
        return ::foundation::core::mint_power_of_two<::foundation::alloc::RingRecordsTag>(count).expect(
            "a count of rows of the metadata log is a power of two");
    }

    [[nodiscard]] uint64_t slot_of_(uint64_t position) const noexcept {
        return uint64_t{turns_.segment_of(position / SegmentRows).raw()} * SegmentRows + position % SegmentRows;
    }

    // Writes a run that passes the end of the turn of the cursor, after the test of the room.
    // Out of line, because it runs one time for each turn.
    CRUCIBLE_NOINLINE void put_across_(Cursor& cursor, uint64_t head, ::fixy::View<T const> rows) noexcept {
        uint64_t written = 0;
        while (written < rows.size()) {
            uint64_t const position = head + written;
            if (position >= cursor.entered_end) enter_next_turn(*this, cursor);
            uint64_t const part = ::fixy::min(rows.size() - written, cursor.entered_end - position);
            ring_.put_run_inside(position + cursor.to_slot,
                                 Run::check(rows.window(written, part).expect("a part lies in its run"))
                                     .expect("a part of a run is no longer than the run"));
            written += part;
        }
    }

    uint64_t const capacity_;
    Ring ring_;
    Turns turns_;
    ::fixy::Atomic<uint64_t> cold_takes_{0};
    // The end of the last turn whose approach the writer made (stop_in_turn_).  Only the writer uses
    // it.
    uint64_t approached_end_ = 0;
    // The place of the writer at its last note, a hint (writer_cpu, writer_home): the bits of a CpuPlace, or
    // kNoPlace before the first note.  One word holds the CPU and the node, so a reader sees one note.
    // Only the writer stores it.  A cell of the struct, or a second cell, would cost each unit with a log
    // up to 1 % of its compile.
    static constexpr uint64_t kNoPlace = ~uint64_t{0};
    ::fixy::Atomic<uint64_t> writer_{kNoPlace};

    // The state of the thread of the releaser, which also runs the steps toward pages and back:
    //   got    whether the kernel gave small pages
    //   fresh  the first segment that had no pages yet, with each one after it
    //   bound  the number of the memory node of the last bind of the range, or kNoNode
    //   seen   the number of the node of the writer at the last look (look_at_writer_), or kNoNode
    //   since  the position of the first look in a row that found that node
    // It stands on a line of its own, because the writer reads the other fields.
    static constexpr uint64_t kNoNode = ~uint64_t{0};
    enum class GotPages : uint64_t {
        huge,
        small,
    };
    struct Keeper {
        GotPages got = GotPages::huge;
        uint64_t fresh = 0;
        uint64_t bound = kNoNode;
        uint64_t seen = kNoNode;
        uint64_t since = 0;
    };
    alignas(64) Keeper keeper_;
    // The flush of a line on this host, and the count of the segments whose lines the releaser wrote out
    // (write_out_).
    ::foundation::os::LineEvictor const evictor_{};
    ::fixy::Atomic<uint64_t> evicted_segments_{0};
};

}  // namespace crucible::detail
