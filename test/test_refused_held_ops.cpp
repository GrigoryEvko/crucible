// A host that refuses memory to the parts that hold the recorded ops: the pop of the ring, the held ops and the detector.
//
// Each case runs on the thread of the test, with no pipeline (test/refused_stages.h).
//
//   - The detector: after each refused request it reports as a new detector does.
//   - The held ops: a refused request leaves them as they are, or it ends all of them.
//   - The ops of a work end with their chunks when a column of them is refused.
//   - The pop: the ring keeps each op after a refusal.

#include "detector_rig.h"
#include "refused_stages.h"
#include "test_harness.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/ScalarTail.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
using crucible::TraceRing;
using crucible::test::Asker;
using crucible::test::check_op;
using crucible::test::lift;
using crucible::test::plant;
using crucible::test::row_of;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::Alloc kAlloc = eff::testing::test().alloc;

// The op at a place of a stream with each kind of take of the detector: new ops, which fill the history and split the
// window table, a period, new ops that break it, so the table comes again from the history, and a second period.
constexpr std::uint64_t kPlaces = 5200;
[[nodiscard]] crucible::SchemaHash schema_at(std::uint64_t place) noexcept {
    if (place < 2500) return crucible::SchemaHash{0x10000 + place};
    if (place < 2700) return crucible::SchemaHash{0x20 + place % 8};
    if (place < 5000) return crucible::SchemaHash{0x20000 + place};
    return crucible::SchemaHash{0x40 + place % 12};
}

// After each refused request the detector holds no op before the refusal, and it reports the boundaries of a new detector
// that gets the rest of the stream.
void test_each_refused_request_of_the_detector() {
    std::uint64_t refusals = 0;
    std::uint64_t boundaries = 0;
    bool was_refused = true;
    for (std::uint64_t refused = 1; was_refused; ++refused) {
        crucible::IterationDetector detector{};
        plant(Asker::the_test, refused, 1);
        std::uint64_t place = 0;
        bool is_lost = false;
        for (; place < kPlaces && !is_lost; ++place)
            is_lost = detector.check(kAlloc, schema_at(place)).is_err();
        was_refused = lift() >= refused;
        CRUCIBLE_TEST_ASSERT(kTest, is_lost == was_refused);
        if (!is_lost) continue;
        ++refusals;
        CRUCIBLE_TEST_ASSERT(kTest, !detector.confirmed && detector.oldest_claimable() == detector.pos_);
        CRUCIBLE_TEST_ASSERT(kTest, detector.table_buckets() == 0 && detector.history_chunks() <= 1);
        crucible::IterationDetector later{};
        for (; place < kPlaces; ++place) {
            bool const is_boundary = check_op(later, schema_at(place));
            CRUCIBLE_TEST_ASSERT(kTest, check_op(detector, schema_at(place)) == is_boundary);
            if (is_boundary) ++boundaries;
        }
    }
    // The chunks of the history and of the table, and their directories.
    ::fixy::report(::fixy::Sink::Out, "  {} refusals of the detector, {} boundaries after them\n", refusals,
                   boundaries);
    CRUCIBLE_TEST_ASSERT(kTest, refusals >= 15 && boundaries >= refusals);
    ::fixy::check::pass(kTest, "  test_each_refused_request_of_the_detector: PASSED\n");
}

// A tail of one scalar.
[[nodiscard]] crucible::ScalarTail short_tail() noexcept {
    crucible::ScalarTail tail{};
    CRUCIBLE_FATAL_INVARIANT(tail.try_append(33, 5, crucible::ScalarType2::INT));
    return tail;
}

[[nodiscard]] bool push_tailed(crucible::PendingOps& ops, std::uint64_t label) noexcept {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{label + 1};
    return ops.try_push_tailed(kAlloc, entry, crucible::HeldRecords{}, {}, {}, {}, short_tail()).is_ok();
}

// A refused chunk of a tail ends each held op, and the next ops start again.  A refused chunk of an op with no tail changes
// nothing, and so does each refused block of a cut.
void test_the_held_ops_after_a_refusal() {
    constexpr std::uint64_t kOps = 700;
    constexpr std::uint64_t kTaken = 300;
    std::uint64_t refused_pushes = 0;
    bool was_refused = true;
    for (std::uint64_t refused = 1; was_refused; ++refused) {
        crucible::PendingOps ops{};
        plant(Asker::the_test, refused, 1);
        std::uint64_t pushed = 0;
        while (pushed < kOps && push_tailed(ops, pushed))
            ++pushed;
        was_refused = lift() >= refused;
        CRUCIBLE_TEST_ASSERT(kTest, was_refused == (pushed < kOps));
        if (!was_refused) continue;
        ++refused_pushes;
        CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && ops.tail_count() == 0 && ops.scalar_count() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, ops.chunk_count() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, push_tailed(ops, 7) && ops.size() == 1 && ops.scalar_count() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, ops.read_op(0).entry.schema_hash == crucible::SchemaHash{8});
    }
    // Three chunks of each of the three queues, and a directory for each.
    CRUCIBLE_TEST_ASSERT(kTest, refused_pushes >= 12);

    crucible::PendingOps plain{};
    std::uint64_t plain_ops = 0;
    for (std::uint64_t const refused : ::fixy::FixedArray<std::uint64_t, 2>{2, 1}) {
        plant(Asker::the_test, refused, 1);
        while (plain.try_push(kAlloc, {}, crucible::HeldRecords{}, {}, {}, {}).is_ok())
            ++plain_ops;
        static_cast<void>(lift());
        CRUCIBLE_TEST_ASSERT(kTest, plain.size() == plain_ops);
    }

    std::uint64_t refused_cuts = 0;
    was_refused = true;
    for (std::uint64_t refused = 1; was_refused; ++refused) {
        crucible::PendingOps ops{};
        for (std::uint64_t label = 0; label < kOps; ++label)
            CRUCIBLE_FATAL_INVARIANT(push_tailed(ops, label));
        std::uint64_t const chunks = ops.chunk_count();
        plant(Asker::the_test, refused, 1);
        was_refused = crucible::PendingOps::try_take_front_blocks(ops, kAlloc, kTaken).is_err();
        CRUCIBLE_TEST_ASSERT(kTest, was_refused == (lift() >= refused));
        CRUCIBLE_TEST_ASSERT(kTest, ops.size() == kOps && ops.tail_count() == kOps && ops.chunk_count() == chunks);
        if (was_refused) ++refused_cuts;
        crucible::PendingOps const cut = crucible::PendingOps::try_take_front_blocks(ops, kAlloc, kTaken)
                                             .expect("the host has memory for the blocks of a cut")
                                             .cut();
        CRUCIBLE_TEST_ASSERT(kTest, cut.size() == kTaken && ops.size() == kOps - kTaken);
        CRUCIBLE_TEST_ASSERT(kTest, ops.read_op(0).entry.schema_hash == crucible::SchemaHash{kTaken + 1});
    }
    // A directory and one chunk for each of the three queues.
    CRUCIBLE_TEST_ASSERT(kTest, refused_cuts == 6);
    ::fixy::check::pass(kTest, "  test_the_held_ops_after_a_refusal: PASSED\n");
}

// The gather has a column for each fact of an op and one for the tails.
void test_a_refused_gather_ends_the_ops() {
    constexpr std::uint64_t kOps = 700;
    constexpr std::uint64_t kColumns = 7;
    for (std::uint64_t refused = 1; refused <= kColumns + 1; ++refused) {
        crucible::PendingOps ops{};
        for (std::uint64_t label = 0; label < kOps; ++label)
            CRUCIBLE_FATAL_INVARIANT(push_tailed(ops, label));
        plant(Asker::the_test, refused, 1);
        auto const gathered = ops.try_gather(kAlloc);
        CRUCIBLE_TEST_ASSERT(kTest, lift() == ::fixy::min(refused, kColumns));
        CRUCIBLE_TEST_ASSERT(kTest, gathered.is_err() == (refused <= kColumns));
        CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && ops.chunk_count() == 0);
    }
    ::fixy::check::pass(kTest, "  test_a_refused_gather_ends_the_ops: PASSED\n");
}

void test_a_refused_pop_keeps_the_ring() {
    constexpr std::uint32_t kOps = 10;
    constexpr std::uint64_t kColumns = 5;
    constexpr auto kMost = TraceRing::ParkEntries::constant<4096>();
    crucible::test::OpenRing ring{};
    for (std::uint32_t op = 0; op < kOps; ++op)
        CRUCIBLE_FATAL_INVARIANT(ring.try_append(row_of(op).entry));
    for (std::uint64_t refused = 1; refused <= kColumns; ++refused) {
        plant(Asker::the_test, refused, 1);
        bool const is_refused = ring.try_pop_columns(kMost).is_err();
        CRUCIBLE_TEST_ASSERT(kTest, lift() == refused && is_refused && ring.size().peek() == kOps);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ring.pop_columns(kMost).size() == kOps && ring.size().peek() == 0);
    ::fixy::check::pass(kTest, "  test_a_refused_pop_keeps_the_ring: PASSED\n");
}

}  // namespace

int main() {
    test_each_refused_request_of_the_detector();
    test_the_held_ops_after_a_refusal();
    test_a_refused_gather_ends_the_ops();
    test_a_refused_pop_keeps_the_ring();
    ::fixy::check::pass(kTest, "test_refused_held_ops: all tests passed\n");
    return 0;
}
