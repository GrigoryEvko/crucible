// The rows of crucible/LogRows.h on random walks and beside a second thread.
//
// A segment has eight rows and one page, so a walk passes many borders and uses each segment
// many times.  The test keeps only the head and the tail for itself.  So the room, each live row
// and the count of the free segments have an answer that does not come from the buffer.  Each
// walk and each race has a fixed seed.
//
// The cases of the pages have rows and segments of the size of the metadata log.  They read the
// bytes and the advice of the mapping from /proc/self/smaps.

#include <crucible/LogRows.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Mutation.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/NumaNode.h>
#include <foundation/reflect/Mix.h>

#include "foundation/smaps_record.h"

#include <cstdint>
#include <utility>

// A row of 512 bytes with a stamp at each end.
struct StampedRow {
    uint64_t stamp = 0;
    ::fixy::FixedArray<uint64_t, 62> body{};
    uint64_t echo = 0;
};
static_assert(sizeof(StampedRow) == 512);

// A row of the bytes of a record of the metadata log.  A segment of them has 704 KiB, so a unit of
// 2 MiB holds parts of three or four segments, and most units share a segment with the next one.
struct RecordSizedRow {
    ::fixy::FixedArray<uint64_t, 22> words{};
};
static_assert(sizeof(RecordSizedRow) == 176);

namespace crucible::detail {

// Rows whose runs cross up to four borders, and rows that come one at a time, as the tails do.
using ManyRows = LogRows<StampedRow, 8, 32, 64>;
using SingleRows = LogRows<StampedRow, 8, 1, 64>;
using PagedRows = LogRows<RecordSizedRow, 4096, 1, uint64_t{64} * 4096>;

void enter_next_turn(ManyRows& rows, ManyRows::Cursor& cursor) noexcept;
void enter_next_turn(SingleRows& rows, SingleRows::Cursor& cursor) noexcept;
void enter_next_turn(PagedRows& rows, PagedRows::Cursor& cursor) noexcept;
void enter_next_turn(ManyRows& rows, ManyRows::Cursor& cursor) noexcept { rows.enter(cursor); }
void enter_next_turn(SingleRows& rows, SingleRows::Cursor& cursor) noexcept { rows.enter(cursor); }
void enter_next_turn(PagedRows& rows, PagedRows::Cursor& cursor) noexcept { rows.enter(cursor); }

}  // namespace crucible::detail

namespace {

using ::crucible::SegmentLines;
using ::crucible::detail::ManyRows;
using ::crucible::detail::SingleRows;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;
constexpr uint64_t kSegment = 8;
// The small segments of the buffers with late ones.
constexpr ::foundation::alloc::RingSegments kSmall{2};

// The address space of a buffer of the test.
template <class Rows>
[[nodiscard]] typename Rows::MappedRows map_rows(uint64_t capacity,
                                                 ::fixy::Option<::foundation::alloc::RingSegments> small,
                                                 ::crucible::LogPages pages = ::crucible::LogPages::small) noexcept {
    return Rows::try_map(kAlloc, capacity, small, pages).expect("the host reserves the address space of a buffer");
}

// A stream of numbers of one seed.
struct Draw {
    uint64_t state = 0;

    [[nodiscard]] uint64_t next(uint64_t bound) noexcept {
        state += 0x9E3779B97F4A7C15ULL;
        return ::foundation::reflect::fmix64(state) % bound;
    }
};

[[nodiscard]] SegmentLines draw_lines(Draw& draw) noexcept {
    return draw.next(2) == 0 ? SegmentLines::in_caches : SegmentLines::in_memory;
}

// The row of a position.  Each reset of a walk starts a lap, and a row of an earlier lap at the
// same position has another stamp.
[[nodiscard]] StampedRow row_at(uint64_t position, uint64_t lap) noexcept {
    StampedRow row{};
    row.stamp = (position + 1) * 1000 + lap;
    row.echo = ~row.stamp;
    return row;
}
[[nodiscard]] bool is_row_at(StampedRow const& row, uint64_t position, uint64_t lap) noexcept {
    return row.stamp == (position + 1) * 1000 + lap && row.echo == ~row.stamp;
}

// Each live row from first up to end holds the values of its position.
template <class Rows>
void check_rows(Rows const& rows, uint64_t first, uint64_t end, uint64_t lap) noexcept {
    uint64_t position = first;
    rows.visit_parts(first, end - first, [&position, lap](::fixy::View<StampedRow const> part) noexcept {
        for (StampedRow const& row : part) {
            CRUCIBLE_TEST_ASSERT(kTest, is_row_at(row, position, lap) && "a live row lost its values");
            ++position;
        }
    });
    CRUCIBLE_TEST_ASSERT(kTest, position == end && "the parts are not the rows of the run");
}

// Puts the rows from head up to head + run.  read_oldest gives the tail.
template <class Rows, uint64_t MostRun, class ReadOldest>
[[nodiscard]] bool put_rows(Rows& rows, typename Rows::Cursor& cursor, uint64_t head, uint64_t run, uint64_t lap,
                            ReadOldest const& read_oldest) noexcept {
    ::fixy::FixedArray<StampedRow, MostRun> source{};
    for (auto const index : source.indices())
        source.set(index, row_at(head + index.raw(), lap));
    return rows.try_put(
        cursor, head,
        ::foundation::alloc::RingRun<StampedRow, MostRun>::check(source.view().prefix_up_to(run)).expect("a run fits"),
        read_oldest);
}

// One thread that writes, releases, provisions, gives back and resets at random.
template <class Rows, uint64_t MostRun>
void walk(uint64_t seed, uint64_t steps) noexcept {
    Draw draw{seed};
    uint64_t const capacity = draw.next(2) == 0 ? 32 : 64;
    // Half of the walks have late segments, which the steps toward pages leave alone.
    bool const has_late = draw.next(2) == 0;
    Rows rows{kAlloc, map_rows<Rows>(capacity, has_late ? ::fixy::some(kSmall) : ::fixy::none)};
    uint64_t head = draw.next(4) == 0 ? 0 : draw.next(1000);
    uint64_t tail = head;
    uint64_t lap = 0;
    uint64_t refusals = 0;
    typename Rows::Cursor cursor = Rows::cursor_at(head);
    ::fixy::AtomicMonotonic<uint64_t> kernel_refusals = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    for (uint64_t step = 0; step < steps; ++step) {
        uint64_t const kind = draw.next(100);
        if (kind < 55) {
            for (uint64_t puts = MostRun == 1 ? 1 + draw.next(32) : 1; puts-- > 0;) {
                uint64_t const run = 1 + draw.next(MostRun);
                bool const has_room = head + run - tail <= capacity;
                auto const read_oldest = [oldest = tail]() noexcept { return oldest; };
                CRUCIBLE_TEST_ASSERT(kTest, rows.has_room(cursor, head + run, read_oldest) == has_room
                                                && "the test of the room and the walk do not agree");
                bool const is_written = put_rows<Rows, MostRun>(rows, cursor, head, run, lap, read_oldest);
                CRUCIBLE_TEST_ASSERT(kTest, is_written == has_room && "the buffer sees another room");
                if (is_written) head += run;
                refusals += is_written ? 0 : 1;
                rows.prefetch(cursor, head);
            }
        } else if (kind < 80) {
            uint64_t const released = tail + draw.next(head - tail + 1);
            check_rows(rows, tail, released, lap);
            rows.leave_turns(tail, released, draw_lines(draw));
            tail = released;
        } else if (kind < 90) {
            static_cast<void>(rows.provide_step(draw.next(6), kernel_refusals, kSmall, draw_lines(draw)));
        } else if (kind < 98) {
            static_cast<void>(rows.give_back_step(draw.next(4)));
        } else {
            rows.leave_each_turn(cursor, tail, head);
            head = 0;
            tail = 0;
            ++lap;
        }
        check_rows(rows, tail, head, lap);
        if (step % 64 != 0) continue;
        // Each segment is free or holds a live turn.  So with pages for each free one, the count of
        // the ready ones tells a segment that is lost or free two times.  A late segment that is
        // free can have pages or none, so the count of a buffer with late ones has two bounds.
        while (rows.provide_step(100, kernel_refusals, kSmall)) {}
        uint64_t const entered = cursor.entered_end / kSegment;
        uint64_t const held = entered - ::fixy::min(entered, tail / kSegment);
        uint64_t const live = capacity / kSegment;
        uint64_t const most = (has_late ? 2 * live : live + 2) - held;
        CRUCIBLE_TEST_ASSERT(kTest, rows.ready_segments() >= live + 2 - held && rows.ready_segments() <= most
                                        && "a segment is lost, or it is free two times");
    }
    CRUCIBLE_TEST_ASSERT(kTest, refusals != 0 && kernel_refusals.get() == 0);
}

// A writer that puts runs of random lengths, beside a reader that checks and releases random
// parts and runs random steps of the keeper.  Half of the buffers have late segments.
template <class Rows, uint64_t MostRun>
void race(uint64_t seed, uint64_t last) noexcept {
    Rows rows{kAlloc, map_rows<Rows>(32, seed % 2 == 0 ? ::fixy::some(kSmall) : ::fixy::none)};
    ::fixy::Atomic<uint64_t> head{0};
    ::fixy::Atomic<uint64_t> tail{0};
    auto writer = [&rows, &head, &tail, seed, last] noexcept {
        Draw draw{seed};
        typename Rows::Cursor cursor = Rows::cursor_at(0);
        for (uint64_t position = 0; position < last;) {
            uint64_t const run = 1 + draw.next(MostRun);
            while (!put_rows<Rows, MostRun>(rows, cursor, position, run, 0,
                                            [&tail]() noexcept { return tail.load_acquire(); }))
                CRUCIBLE_SPIN_PAUSE;
            position += run;
            head.store_release(position);
        }
    };
    auto reader = [&rows, &head, &tail, seed, last] noexcept {
        Draw draw{seed + 77};
        ::fixy::AtomicMonotonic<uint64_t> kernel_refusals = ::fixy::mint_atomic_monotonic<uint64_t>(0);
        for (uint64_t position = 0; position < last;) {
            uint64_t const released = position + draw.next(head.load_acquire() - position + 1);
            check_rows(rows, position, released, 0);
            rows.leave_turns(position, released, draw_lines(draw));
            tail.store_release(released);
            position = released;
            uint64_t const kind = draw.next(8);
            if (kind < 3) static_cast<void>(rows.provide_step(draw.next(7), kernel_refusals, kSmall, draw_lines(draw)));
            if (kind == 3) static_cast<void>(rows.give_back_step(draw.next(3)));
        }
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the writer and the reader share the rows on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(writer), std::move(reader))
        .expect("the thread door starts the writer and the reader");
}

using ::crucible::LogPages;
using ::crucible::detail::PagedRows;
using ::crucible::test::AdvisedBytes;
using ::crucible::test::MappingAdvice;

constexpr uint64_t kPagedSegment = 4096;
constexpr uint64_t kPagedBytes = kPagedSegment * sizeof(RecordSizedRow);

// The bytes that a buffer at rest adds to the mappings with the advice for huge pages.  The writer took
// the first taken segments, with one row in each turn, and the reader released the first two of them.
// A turn of one row adds no page, because the provisioner made each page before.
[[nodiscard]] AdvisedBytes advised_at_rest(uint64_t taken, LogPages pages) noexcept {
    constexpr uint64_t kReleased = 2;
    AdvisedBytes const before = ::crucible::test::bytes_with_advice(kTest, MappingAdvice::huge);
    PagedRows rows{kAlloc, map_rows<PagedRows>(uint64_t{64} * kPagedSegment, ::fixy::some(kSmall), pages)};
    ::fixy::AtomicMonotonic<uint64_t> refusals = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    while (rows.provide_step(16, refusals, ::foundation::alloc::RingSegments{0})) {}
    CRUCIBLE_TEST_ASSERT(kTest, rows.ready_segments() == 16 && refusals.get() == 0);
    PagedRows::Cursor cursor = PagedRows::cursor_at(0);
    ::fixy::FixedArray<RecordSizedRow, 1> const row{};
    for (uint64_t turn = 0; turn < taken; ++turn) {
        bool const is_written = rows.try_put(cursor, turn * kPagedSegment, PagedRows::Run::of(row.view()),
                                             []() noexcept { return uint64_t{0}; });
        CRUCIBLE_TEST_ASSERT(kTest, is_written);
    }
    rows.leave_turns(0, kReleased * kPagedSegment);
    while (rows.give_back_step(1)) {}
    CRUCIBLE_TEST_ASSERT(kTest, rows.ready_segments() == 1 && rows.cold_takes() == 0);
    AdvisedBytes const rest = ::crucible::test::bytes_with_advice(kTest, MappingAdvice::huge);
    return AdvisedBytes{.mapped = rest.mapped - before.mapped, .held = rest.held - before.held};
}

// A buffer at rest keeps the pages of its live segments and of one ready one.  The ready one is the
// first small segment, so the range with the advice holds the live segments alone.  The segments
// from the third on begin with a unit of 2 MiB, and each later border of a unit cuts a segment.
void test_a_rest_keeps_the_live_segments_alone() {
    for (uint64_t taken = 3; taken <= 15; ++taken) {
        uint64_t const live_bytes = (taken - 2) * kPagedBytes;
        AdvisedBytes bytes = advised_at_rest(taken, LogPages::huge);
        // A host with pages of another size gives no advice (ReservedRing).
        if (bytes.mapped == 0) return;
        // A scan of khugepaged, one in some seconds, can fill a unit between the rest and the read.
        if (bytes.held != live_bytes) bytes = advised_at_rest(taken, LogPages::huge);
        CRUCIBLE_TEST_ASSERT(kTest, bytes.held == live_bytes && "a part of a free segment kept its pages");
    }
    ::fixy::check::pass(kTest, "  a rest keeps the live segments alone: PASSED\n");
}

// The buffer counts each segment whose lines the releaser wrote out, at the end of a turn and after the
// fill of new pages, and no other one.
void test_the_segments_written_out_have_a_count() {
    SingleRows rows{kAlloc, map_rows<SingleRows>(64, ::fixy::some(kSmall))};
    ::fixy::AtomicMonotonic<uint64_t> refusals = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    CRUCIBLE_TEST_ASSERT(kTest, rows.provide_step(1, refusals, kSmall));
    CRUCIBLE_TEST_ASSERT(kTest, rows.evicted_segments() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, rows.provide_step(2, refusals, kSmall, SegmentLines::in_memory));
    CRUCIBLE_TEST_ASSERT(kTest, rows.evicted_segments() == 1);
    // No step finds work, so no segment gets new pages.
    CRUCIBLE_TEST_ASSERT(kTest, !rows.provide_step(2, refusals, kSmall, SegmentLines::in_memory));
    SingleRows::Cursor cursor = SingleRows::cursor_at(0);
    for (uint64_t head = 0; head < 3 * kSegment; ++head) {
        bool const is_written =
            put_rows<SingleRows, 1>(rows, cursor, head, 1, 0, []() noexcept { return uint64_t{0}; });
        CRUCIBLE_TEST_ASSERT(kTest, is_written);
    }
    rows.leave_turns(0, kSegment + 3, SegmentLines::in_memory);
    CRUCIBLE_TEST_ASSERT(kTest, rows.evicted_segments() == 2);
    rows.leave_turns(kSegment + 3, 2 * kSegment);
    CRUCIBLE_TEST_ASSERT(kTest, rows.evicted_segments() == 2);
    ::fixy::check::pass(kTest, "  the segments that the releaser wrote out have a count: PASSED\n");
}

// The buffer has no CPU of its writer before the first note, and one that a mask can name after it.
void test_the_writer_leaves_its_cpu() {
    SingleRows rows{kAlloc, map_rows<SingleRows>(64, ::fixy::none)};
    CRUCIBLE_TEST_ASSERT(kTest, rows.writer_cpu().is_none());
    rows.note_writer();
    CRUCIBLE_TEST_ASSERT(kTest, rows.writer_cpu().is_some_and([](auto cpu) noexcept {
        return ::foundation::algebra::lattices::mask_of_cpu(cpu).is_some();
    }));
    ::fixy::check::pass(kTest, "  the writer leaves its CPU: PASSED\n");
}

// A memory node is the home of a writer kHomeTurns turns after the first look of the releaser that found
// it there.  A writer that goes back and forth has no home, however long it does so, and a node past the
// base names none.
void test_a_writer_has_a_home_after_some_turns() {
    using ::foundation::os::NumaNodeId;
    SingleRows rows{kAlloc, map_rows<SingleRows>(64, ::fixy::none)};
    SingleRows::Cursor cursor = SingleRows::cursor_at(0);
    uint64_t head = 0;
    // Writes the turns on the node, and releases each one.  The result is the home of the writer.
    auto const home_after = [&rows, &cursor, &head](uint32_t node, uint64_t turns) noexcept {
        for (uint64_t turn = 0; turn < turns; ++turn) {
            uint64_t const tail = head;
            rows.note_writer_at({.cpu = 3, .node = node});
            for (; head < tail + kSegment; ++head) {
                bool const is_written =
                    put_rows<SingleRows, 1>(rows, cursor, head, 1, 0, [tail]() noexcept { return tail; });
                CRUCIBLE_TEST_ASSERT(kTest, is_written);
            }
            rows.leave_turns(tail, head);
        }
        return rows.writer_home(head);
    };
    constexpr uint64_t kTurns = SingleRows::kHomeTurns;
    auto const second = ::fixy::some(NumaNodeId::constant<1>());
    CRUCIBLE_TEST_ASSERT(kTest, rows.writer_home(0).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, home_after(1, kTurns).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, home_after(1, 1) == second);
    CRUCIBLE_TEST_ASSERT(kTest, home_after(1, 1000) == second);
    for (int round = 0; round < 10; ++round) {
        CRUCIBLE_TEST_ASSERT(kTest, home_after(0, kTurns).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, home_after(1, kTurns).is_none());
    }
    CRUCIBLE_TEST_ASSERT(kTest, home_after(1, 1) == second);
    CRUCIBLE_TEST_ASSERT(kTest, home_after(::foundation::os::kMaxNumaNodes, 2 * kTurns).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, rows.writer_cpu().is_some());
    ::fixy::check::pass(kTest, "  a writer has a home after some turns on a node: PASSED\n");
}

// A buffer with small pages gives the kernel no advice, so no fault of it waits for a compaction.
void test_small_pages_give_no_advice() {
    CRUCIBLE_TEST_ASSERT(kTest, advised_at_rest(7, LogPages::small).mapped == 0);
    ::fixy::check::pass(kTest, "  small pages give no advice: PASSED\n");
}

}  // namespace

int main() {
    test_a_rest_keeps_the_live_segments_alone();
    test_small_pages_give_no_advice();
    test_the_segments_written_out_have_a_count();
    test_the_writer_leaves_its_cpu();
    test_a_writer_has_a_home_after_some_turns();
    for (uint64_t seed = 1; seed <= 20; ++seed) {
        walk<ManyRows, 32>(seed, 2000);
        walk<SingleRows, 1>(seed + 1000, 2000);
    }
    ::fixy::check::pass(kTest, "  random walks keep each row and each segment: PASSED\n");
    for (uint64_t seed = 1; seed <= 4; ++seed) {
        race<ManyRows, 32>(seed, 20000);
        race<SingleRows, 1>(seed, 10000);
    }
    ::fixy::check::pass(kTest, "  a reader beside a writer finds each row: PASSED\n");
    ::fixy::check::pass(kTest, "test_log_rows: all tests passed\n");
    return 0;
}
