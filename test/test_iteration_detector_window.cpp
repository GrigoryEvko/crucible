// The detector finds a period that starts at any op of the stream, keeps a
// bounded history, and states the oldest op that a future iteration can hold.

#include <crucible/IterationDetector.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::IterationDetector;
using crucible::SchemaHash;
using crucible::ShapeHash;

namespace {

constexpr uint64_t K = IterationDetector::K;

// The allocation capability of each detector of the test.
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The schema of op k of the periodic body that the tests record.  The body
// has eight ops, and each op occurs once in it.
SchemaHash periodic_op(uint64_t k) { return SchemaHash{0x100 + k % 8}; }

// Feeds prefix_ops ops that never occur again, then the eight-op body for
// the given number of iterations.  Returns the boundaries that the body gives,
// and checks that each one after the first three reports a length of eight,
// eight ops after the boundary before it.
uint32_t feed_prefix_then_body(IterationDetector& detector, uint64_t prefix_ops, uint32_t iterations) {
    for (uint64_t i = 0; i < prefix_ops; ++i)
        (void)detector.check(kAlloc, SchemaHash{0x1000000 + i}, ShapeHash{0x2000000 + i});
    uint32_t boundaries = 0;
    uint64_t last_boundary = 0;
    for (uint64_t n = 0; n < uint64_t{iterations} * 8; ++n) {
        if (!detector.check(kAlloc, periodic_op(n))) continue;
        ++boundaries;
        if (boundaries > 3) {
            CRUCIBLE_TEST_ASSERT(kTest, detector.last_completed_len == 8);
            CRUCIBLE_TEST_ASSERT(kTest, n - last_boundary == 8);
        }
        last_boundary = n;
    }
    return boundaries;
}

void expect_period_after_prefix(uint64_t prefix_ops) {
    IterationDetector d;
    const uint32_t boundaries = feed_prefix_then_body(d, prefix_ops, 400);
    CRUCIBLE_TEST_ASSERT(kTest, boundaries >= 395);
    CRUCIBLE_TEST_ASSERT(kTest, d.confirmed);
}

void test_prefix_that_never_recurs() {
    // The ops before the training loop occur one time.  The detector finds
    // the period of the loop all the same, two iterations after the loop
    // starts, at each length of the prefix.
    expect_period_after_prefix(5);
    expect_period_after_prefix(1);
    expect_period_after_prefix(4093);
    expect_period_after_prefix(100000);
}

void test_history_is_bounded() {
    // Ops that never repeat give no period.  The detector forgets its oldest
    // op for each new op once the history holds its most ops.  It also removes
    // the window of that op, so the table stops at 3 windows for 8 slots.
    constexpr uint64_t kHistoryBound = uint64_t{1} << 19;
    constexpr uint64_t kBucketBound = kHistoryBound / 3 * 8 / 1024 + 1;
    IterationDetector d;
    for (uint64_t i = 0; i < 3 * kHistoryBound; ++i) {
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, SchemaHash{0x7000000 + i}));
        CRUCIBLE_TEST_ASSERT(kTest, d.pos_ - d.base_ <= kHistoryBound);
        CRUCIBLE_TEST_ASSERT(kTest, d.history_chunks() <= kHistoryBound / 1024 + 1);
        CRUCIBLE_TEST_ASSERT(kTest, d.table_buckets() <= kBucketBound);
    }
    CRUCIBLE_TEST_ASSERT(kTest, kHistoryBound == IterationDetector::HISTORY_MAX_CAPACITY);
    CRUCIBLE_TEST_ASSERT(kTest, d.history_chunks() >= kHistoryBound / 1024);
    // The detector still finds a period after the bound.
    CRUCIBLE_TEST_ASSERT(kTest, feed_prefix_then_body(d, 0, 400) >= 395);
}

uint32_t boundaries_of_long_body(uint32_t length) {
    IterationDetector d;
    uint32_t boundaries = 0;
    for (uint64_t n = 0; n < uint64_t{length} * 3; ++n)
        boundaries += d.check(kAlloc, SchemaHash{0x9000000 + n % length}) ? 1u : 0u;
    CRUCIBLE_TEST_ASSERT(kTest, d.pos_ - d.base_ <= IterationDetector::HISTORY_MAX_CAPACITY);
    return boundaries;
}

void test_period_past_the_bound_gives_no_boundary() {
    // A body of MAX_PERIOD ops has its square in the largest ring.  A body
    // one op longer does not, and gives no boundary.
    CRUCIBLE_TEST_ASSERT(kTest, boundaries_of_long_body(IterationDetector::MAX_PERIOD) > 0);
    CRUCIBLE_TEST_ASSERT(kTest, boundaries_of_long_body(IterationDetector::MAX_PERIOD + 1) == 0);
}

// Runs some equal forwards of length ops, and gives how many of their exits
// report an iteration.
uint32_t iterations_of_forwards(IterationDetector& detector, uint32_t length, uint32_t forwards) {
    IterationDetector::ForwardEnd end{};
    end.length = length;
    end.is_whole = true;
    uint32_t iterations = 0;
    for (uint32_t forward = 0; forward < forwards; ++forward) {
        detector.note_mark(IterationDetector::MarkKind::forward_entry, detector.pos_, detector.pos_);
        for (uint64_t op = 0; op < length; ++op)
            (void)detector.check(kAlloc, SchemaHash{0x9000000 + op});
        iterations += detector.end_forward(end) ? 1u : 0u;
    }
    return iterations;
}

void test_a_forward_past_the_bound_gives_no_iteration() {
    // The build of a region has room for MAX_PERIOD ops.  A forward one op
    // longer gives no iteration, and neither does one that is longer than the
    // history.  The next forwards that fit give iterations again.
    IterationDetector d;
    CRUCIBLE_TEST_ASSERT(kTest, iterations_of_forwards(d, IterationDetector::MAX_PERIOD, 3) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, iterations_of_forwards(d, IterationDetector::MAX_PERIOD + 1, 3) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, iterations_of_forwards(d, IterationDetector::HISTORY_MAX_CAPACITY + 1, 2) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, iterations_of_forwards(d, 8, 3) == 2);
}

void test_oldest_claimable_holds_each_iteration() {
    // Each iteration that a boundary reports starts at or after each value
    // that oldest_claimable gave before the boundary, and the value never
    // decreases between two restarts.  The stream has a prefix that never
    // recurs, a period, a gap that breaks the period one time, and an
    // eleven-op body whose window of five ops occurs three times in it.
    IterationDetector d;
    uint64_t floor_before = 0;
    uint32_t boundaries = 0;
    auto feed_op = [&](SchemaHash schema) {
        const uint64_t floor_now = d.oldest_claimable();
        CRUCIBLE_TEST_ASSERT(kTest, floor_now >= floor_before);
        floor_before = floor_now;
        if (!d.check(kAlloc, schema)) return;
        ++boundaries;
        const uint64_t iteration_start = d.pos_ - K - d.last_completed_len;
        CRUCIBLE_TEST_ASSERT(kTest, iteration_start >= floor_now);
    };
    for (uint64_t i = 0; i < 37; ++i)
        feed_op(SchemaHash{0x5000000 + i});
    for (uint64_t n = 0; n < 8 * 40; ++n)
        feed_op(periodic_op(n));
    for (uint64_t n = 3; n < 8 * 40; ++n)
        feed_op(periodic_op(n));
    for (uint64_t n = 0; n < 11 * 40; ++n) {
        const uint64_t phase = n % 11;
        feed_op(SchemaHash{phase < 9 ? 1 + phase % 3 : phase - 8});
    }
    CRUCIBLE_TEST_ASSERT(kTest, boundaries > 60);
}

uint64_t next_random(uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    uint64_t mixed = state;
    mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9ULL;
    mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EBULL;
    return mixed ^ (mixed >> 31);
}

// Notes a gap in the detector, and feeds the same periodic streams of random bodies to
// it and to a detector with no history.  Checks that each op gives one answer from the
// two.  Gives the count of the boundaries.
uint32_t expect_a_fresh_history(IterationDetector& detector, uint64_t seed) {
    detector.note_gap();
    CRUCIBLE_TEST_ASSERT(kTest, detector.oldest_claimable() == detector.pos_);
    CRUCIBLE_TEST_ASSERT(kTest, detector.history_chunks() <= 1 && detector.table_buckets() == 0);
    IterationDetector fresh;
    uint32_t boundaries = 0;
    for (uint32_t body = 0; body < 6; ++body) {
        // The keys come from three letters, so windows and squares repeat inside a body.
        const uint64_t length = 3 + next_random(seed) % 40;
        const uint64_t letters = next_random(seed);
        for (uint64_t n = 0; n < length * 12; ++n) {
            uint64_t state = letters + n % length;
            const SchemaHash schema{1 + next_random(state) % 3};
            const bool is_boundary = fresh.check(kAlloc, schema);
            CRUCIBLE_TEST_ASSERT(kTest, detector.check(kAlloc, schema) == is_boundary);
            CRUCIBLE_TEST_ASSERT(kTest,
                                 detector.pos_ - detector.oldest_claimable() == fresh.pos_ - fresh.oldest_claimable());
            if (!is_boundary) continue;
            CRUCIBLE_TEST_ASSERT(kTest, detector.last_completed_len == fresh.last_completed_len);
            ++boundaries;
        }
    }
    return boundaries;
}

void test_a_gap_starts_the_history_again() {
    // After a gap the detector gives the same answers as one with no history, whatever
    // the history held: no op, ops that never recur, an accepted period, and each of
    // them in a history that grew.  No history of the test refutes a period.
    uint32_t boundaries = 0;
    for (const uint64_t prefix_ops : ::fixy::FixedArray<uint64_t, 7>{0, 1, 4, 5, 4093, 5000, 20000}) {
        IterationDetector searching;
        CRUCIBLE_TEST_ASSERT(kTest, feed_prefix_then_body(searching, prefix_ops, 0) == 0);
        boundaries += expect_a_fresh_history(searching, prefix_ops);

        IterationDetector accepted;
        CRUCIBLE_TEST_ASSERT(kTest, feed_prefix_then_body(accepted, prefix_ops, 40) > 30 && accepted.confirmed);
        CRUCIBLE_TEST_ASSERT(kTest, accepted.refuted_count_ == 0);
        boundaries += expect_a_fresh_history(accepted, prefix_ops + 1);
    }
    // A gap before each op leaves a history of one op, and no window.
    IterationDetector torn;
    for (uint64_t n = 0; n < 10000; ++n) {
        torn.note_gap();
        CRUCIBLE_TEST_ASSERT(kTest, !torn.check(kAlloc, SchemaHash{0xA000000 + n}));
        CRUCIBLE_TEST_ASSERT(kTest, torn.pos_ - torn.base_ == 1 && torn.signature_len.get() == 1);
    }
    boundaries += expect_a_fresh_history(torn, 78);
    // A forward mark whose window repeats names no phase.  The search then runs with
    // the marks, and a mark before the gap names no phase of a period after it.
    IterationDetector marked;
    for (uint64_t n = 0; n < uint64_t{12} * 20; ++n) {
        const uint64_t place = n % 12;
        if (place == 0) marked.note_mark(IterationDetector::MarkKind::forward_entry, marked.pos_, marked.pos_);
        static_cast<void>(marked.check(kAlloc, SchemaHash{place % 6 == 5 ? 0x600 + place : 0x500 + place % 6}));
    }
    CRUCIBLE_TEST_ASSERT(kTest, marked.forward_marks_.names_no_phase() && marked.refuted_count_ == 0);
    boundaries += expect_a_fresh_history(marked, 79);
    CRUCIBLE_TEST_ASSERT(kTest, boundaries > 200);
}

// The letter at n of the differences of the Thue-Morse sequence.  No block of this
// sequence repeats at once, so a body of it holds no square, and each window of five
// letters comes again soon.
uint64_t square_free_letter(uint64_t n) {
    const auto parity = [](uint64_t value) { return ::fixy::popcount(value) % 2 == 0 ? uint64_t{0} : uint64_t{1}; };
    return 1 + parity(n + 1) - parity(n);
}

void test_a_gap_after_a_growth_fits_the_table() {
    // The windows of the body repeat up to its last ops, so the first iteration starts
    // there, and the detector holds nearly three copies of the body.  The history then
    // grows while the period holds, and the window table does not grow with it.  The
    // table after the gap grows again with the windows of the new ops.  A table with no
    // empty slot would give the search of a slot no end.
    constexpr uint64_t kBody = 2800;
    IterationDetector d;
    uint64_t chunks_at_period = 0;
    for (uint64_t n = 0; n < 3 * kBody && d.history_chunks() <= 8; ++n) {
        const uint64_t place = n % kBody;
        const uint64_t key = place < kBody - 10 ? 1 + square_free_letter(place) : 0x700 + place;
        static_cast<void>(d.check(kAlloc, SchemaHash{key}));
        if (d.confirmed && chunks_at_period == 0) chunks_at_period = d.history_chunks();
    }
    CRUCIBLE_TEST_ASSERT(kTest, d.confirmed && chunks_at_period < 8 && d.history_chunks() > 8);
    d.note_gap();
    for (uint64_t n = 0; n < 16384; ++n)
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, SchemaHash{0xB000000 + n}));
    CRUCIBLE_TEST_ASSERT(kTest, feed_prefix_then_body(d, 0, 40) > 30);
}

void test_a_gap_in_a_forward_gives_its_ops_back() {
    // A forward with a gap gives no iteration, so no later report claims its ops.  A
    // forward whose entry is at the gap keeps them, and its exit tells if it is whole.
    IterationDetector d;
    CRUCIBLE_TEST_ASSERT(kTest, iterations_of_forwards(d, 8, 3) == 2);
    d.note_mark(IterationDetector::MarkKind::forward_entry, d.pos_, d.pos_);
    const uint64_t entry = d.pos_;
    for (uint64_t op = 0; op < 4; ++op)
        static_cast<void>(d.check(kAlloc, SchemaHash{0x9000000 + op}));
    CRUCIBLE_TEST_ASSERT(kTest, d.oldest_claimable() == entry);
    d.note_gap();
    static_cast<void>(d.check(kAlloc, SchemaHash{0x9000000 + 5}));
    CRUCIBLE_TEST_ASSERT(kTest, d.oldest_claimable() == d.pos_);
    IterationDetector::ForwardEnd end{};
    end.length = 5;
    end.is_whole = true;
    CRUCIBLE_TEST_ASSERT(kTest, !d.end_forward(end));
    // The print of the forwards before the gap stays, so the next equal one is an
    // iteration, also with a gap at its entry.
    d.note_gap();
    CRUCIBLE_TEST_ASSERT(kTest, iterations_of_forwards(d, 8, 1) == 1);
}

// Where the recording refuses the op of each iteration of the marks.
enum class RefusedOp : uint8_t {
    none,
    first,
    middle,
};

// Runs equal iterations of 20 ops, each with a step mark before its first op.  The
// recording refuses one op of each, and the detector gets its gap or not.  Gives the
// count of the boundaries, and checks the length of each.
uint32_t boundaries_of_steps(IterationDetector& detector, RefusedOp refused, bool gives_gap, uint32_t steps) {
    constexpr uint64_t kStepOps = 20;
    constexpr uint64_t kMiddle = 7;
    uint32_t boundaries = 0;
    for (uint32_t step = 0; step < steps; ++step) {
        detector.note_mark(IterationDetector::MarkKind::iteration_entry, detector.pos_, detector.pos_);
        for (uint64_t op = 0; op < kStepOps; ++op) {
            const bool is_refused =
                (refused == RefusedOp::first && op == 0) || (refused == RefusedOp::middle && op == kMiddle);
            if (is_refused) {
                if (gives_gap) detector.note_gap();
                continue;
            }
            if (!detector.check(kAlloc, SchemaHash{0x300 + op})) continue;
            ++boundaries;
            CRUCIBLE_TEST_ASSERT(kTest,
                                 detector.last_completed_len == (refused == RefusedOp::none ? kStepOps : kStepOps - 1));
        }
    }
    return boundaries;
}

void test_steps_that_miss_the_same_op_give_no_boundary() {
    // Two steps that miss the same op are equal streams, so the marks alone prove an
    // iteration of 19 ops.  With the gap in the detector no such iteration comes, also
    // when the refused op is the first one after the mark.  The marks stay the source,
    // and the steps after the last gap give boundaries again: the first of them comes
    // at the third whole step.
    for (const RefusedOp refused : ::fixy::FixedArray<RefusedOp, 2>{RefusedOp::first, RefusedOp::middle}) {
        IterationDetector blind;
        CRUCIBLE_TEST_ASSERT(kTest, boundaries_of_steps(blind, refused, false, 8) > 0);
        IterationDetector d;
        CRUCIBLE_TEST_ASSERT(kTest, boundaries_of_steps(d, refused, true, 8) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, d.source() == IterationDetector::BoundarySource::iteration_mark);
        CRUCIBLE_TEST_ASSERT(kTest, boundaries_of_steps(d, RefusedOp::none, true, 8) == 6);
        CRUCIBLE_TEST_ASSERT(kTest, d.boundary_source() == IterationDetector::BoundarySource::iteration_mark);
    }
}

}  // namespace

int main() {
    test_prefix_that_never_recurs();
    test_history_is_bounded();
    test_period_past_the_bound_gives_no_boundary();
    test_a_forward_past_the_bound_gives_no_iteration();
    test_oldest_claimable_holds_each_iteration();
    test_a_gap_starts_the_history_again();
    test_a_gap_after_a_growth_fits_the_table();
    test_a_gap_in_a_forward_gives_its_ops_back();
    test_steps_that_miss_the_same_op_give_no_boundary();
    return 0;
}
