// TraceRing::try_record reserves the slot of the trace ring before the
// metadata log takes the records of the op.
//
// The ring and the log here have no consumer, so the ring fills after
// CAPACITY ops and stays full.  A full ring refuses the op, and the log must
// then hold no record of it: a record with no op in the ring is a record that
// no op names.  An op with no records takes no metadata index.  A full log
// refuses the op too, so the ring holds no op whose records are lost.  An op with
// a tail that a full buffer refuses leaves each buffer as it was.  Each test holds
// a ring and a log of its own.  The reservation is
// private to the doors of the ring, so no test holds one (the fixtures
// neg_tracering_reservation_named and neg_tracering_try_reserve_called).

#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "test_harness.h"
#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::MetaIndex;
using crucible::MetaLog;
using crucible::TraceRing;
using crucible::test::LocalLog;
using crucible::test::LocalRing;
using crucible::test::make_test_ring_seed;

namespace {

// The records of one op with one input and one output.
using OpMetas = ::fixy::FixedArray<crucible::TensorMeta, 2>;

// The records of a log that fills.  The run is on the heap, off the stack.
constexpr uint32_t kFillRecords = 4096;

[[nodiscard]] TraceRing::Entry entry_with_two_tensors(uint64_t schema) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{schema};
    entry.shape_hash = crucible::ShapeHash{schema + 1};
    entry.num_inputs = 1;
    entry.num_outputs = 1;
    return entry;
}

[[nodiscard]] bool record(LocalRing& ring, LocalLog& log, const TraceRing::Entry& entry, OpMetas const& metas) {
    return crucible::test::with_synthetic_op(entry, metas, 2, [&ring, &log](crucible::ValidatedOp const& op) {
        return crucible::test::record_local(ring, log, op);
    });
}

// Drains one entry and its metadata index.  The ring holds at least one.
[[nodiscard]] MetaIndex drain_meta_start(LocalRing& ring, TraceRing::Entry& out_entry) {
    auto entries = ::fixy::mint_keyed(::fixy::fixed_array_owner<TraceRing::Entry, 1>);
    auto meta_starts = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, 1>);
    uint32_t const drained = ring.with_consumer([&entries, &meta_starts](TraceRing::Consumer& end) noexcept {
        return entries.with_mut([&end, &meta_starts](auto entry_run) noexcept {
            return meta_starts.with_mut([&end, &entry_run](auto meta_run) noexcept {
                return TraceRing::drain(end, std::move(entry_run), std::move(meta_run));
            });
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, drained == 1);
    out_entry = entries.read(::fixy::index<0>());
    return meta_starts.read(::fixy::index<0>());
}

[[nodiscard]] uint64_t ring_produced(LocalRing const& ring) {
    return ring.with_owner([](TraceRing const& owner) noexcept { return owner.total_produced(); });
}

[[nodiscard]] uint64_t log_produced(LocalLog const& log) {
    return log.with_owner([](MetaLog const& owner) noexcept { return owner.total_produced().raw(); });
}

void test_full_ring_leaves_no_record_in_the_log() {
    LocalRing ring{::foundation::effects::testing::test().alloc, make_test_ring_seed()};
    LocalLog log{::foundation::effects::testing::test().alloc};
    const OpMetas metas{};

    // No consumer drains the ring, so CAPACITY entries fill it.
    crucible::test::with_test_entry(entry_with_two_tensors(0x100), [&ring](TraceRing::ValidatedEntry entry) noexcept {
        ring.with_producer([entry](TraceRing::Producer& end) noexcept {
            for (uint32_t i = 0; i < TraceRing::CAPACITY; ++i)
                CRUCIBLE_TEST_ASSERT(kTest, TraceRing::try_append(end, entry));
        });
    });

    CRUCIBLE_TEST_ASSERT(kTest, !record(ring, log, entry_with_two_tensors(0x200), metas) && "a full ring took an op");
    CRUCIBLE_TEST_ASSERT(kTest, log_produced(log) == 0 && "the full ring refused the op, and the log took its records");
    CRUCIBLE_TEST_ASSERT(kTest, ring_produced(ring) == TraceRing::CAPACITY);
}

void test_op_with_no_records_takes_no_index() {
    LocalRing ring{::foundation::effects::testing::test().alloc, make_test_ring_seed()};
    LocalLog log{::foundation::effects::testing::test().alloc};

    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{0x300};
    entry.shape_hash = crucible::ShapeHash{0x301};
    auto const sealed = crucible::test::seal_entry(entry);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::record_local(ring, log, crucible::test::certify_synthetic_op(sealed)));
    CRUCIBLE_TEST_ASSERT(kTest, ring_produced(ring) == 1 && log_produced(log) == 0);
    TraceRing::Entry drained{};
    CRUCIBLE_TEST_ASSERT(kTest, !drain_meta_start(ring, drained).is_valid() && "an op with no records named records");
    CRUCIBLE_TEST_ASSERT(kTest, drained.schema_hash == entry.schema_hash);

    // The next op with records takes the first records of the log.
    const OpMetas metas{};
    CRUCIBLE_TEST_ASSERT(kTest, record(ring, log, entry_with_two_tensors(0x310), metas));
    const MetaIndex meta_start = drain_meta_start(ring, drained);
    CRUCIBLE_TEST_ASSERT(kTest, meta_start.is_valid() && meta_start.raw() == 0 && "the op did not name its records");
    CRUCIBLE_TEST_ASSERT(kTest, log_produced(log) == 2);
}

void test_op_names_the_records_it_appended() {
    LocalRing ring{::foundation::effects::testing::test().alloc, make_test_ring_seed()};
    LocalLog log{::foundation::effects::testing::test().alloc};
    const OpMetas metas{};

    for (uint64_t op = 0; op < 3; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, record(ring, log, entry_with_two_tensors(0x400 + op), metas));
    for (uint64_t op = 0; op < 3; ++op) {
        TraceRing::Entry drained{};
        const MetaIndex meta_start = drain_meta_start(ring, drained);
        CRUCIBLE_TEST_ASSERT(kTest, drained.schema_hash == crucible::SchemaHash{0x400 + op});
        CRUCIBLE_TEST_ASSERT(kTest, meta_start.is_valid() && meta_start.raw() == 2 * op
                                        && "an op named the records of another op");
    }
}

// True when the stream has a gap in front of the next entry.
[[nodiscard]] bool has_gap_at_the_head(LocalRing const& ring) {
    return ring.with_owner([](TraceRing const& owner) noexcept {
        return owner.has_gap_from(crucible::TracePosition{owner.total_produced()});
    });
}

// A full log refuses the whole op, so the ring holds no op whose records are lost.  The refusal
// alone changes nothing.  The same op goes in after the log gave room, and the stream has no
// gap.  An op that the producer gives up counts, and it leaves a gap.
void test_full_log_refuses_the_whole_op() {
    LocalRing ring{::foundation::effects::testing::test().alloc, make_test_ring_seed()};
    LocalLog log{::foundation::effects::testing::test().alloc};

    // No consumer releases the log, so the appends fill it.
    const ::fixy::HeapArray<crucible::TensorMeta> run = ::fixy::mint_heap_array(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<crucible::TensorMeta>::constant<kFillRecords>(),
        crucible::TensorMeta{});
    crucible::MetaRun const records = crucible::mint_checked_meta_run(run.view());
    log.with_producer([records](MetaLog::Producer& end) noexcept {
        for (uint32_t i = 0; i < MetaLog::DEFAULT_CAPACITY / kFillRecords; ++i)
            CRUCIBLE_TEST_ASSERT(kTest, MetaLog::try_append(end, records).is_valid());
    });
    CRUCIBLE_TEST_ASSERT(kTest, log.with_owner([](MetaLog const& owner) noexcept { return owner.size().peek(); })
                                    == MetaLog::DEFAULT_CAPACITY);

    const OpMetas metas{};
    const auto try_op = [&ring, &log, &metas](uint64_t schema) {
        return crucible::test::with_synthetic_op(
            entry_with_two_tensors(schema), metas, 2, [&ring, &log](crucible::ValidatedOp const& op) {
                return crucible::test::try_record_local(ring, log, op)
                    .match([](::fixy::Unit) noexcept { return ::fixy::Option<crucible::FullBuffer>{}; },
                           [](crucible::FullBuffer full) noexcept { return ::fixy::some(full); });
            });
    };
    const auto refused_ops = [&log]() {
        return log.with_owner([](MetaLog const& owner) noexcept { return owner.refused_ops(); });
    };
    CRUCIBLE_TEST_ASSERT(kTest, try_op(0x500) == ::fixy::some(crucible::FullBuffer::log_records));
    CRUCIBLE_TEST_ASSERT(kTest, ring_produced(ring) == 0 && "the ring took an op whose records the log refused");
    CRUCIBLE_TEST_ASSERT(kTest, refused_ops() == 0 && !has_gap_at_the_head(ring));

    log.with_consumer([](MetaLog::Consumer& end) noexcept { MetaLog::release_to(end, MetaIndex{kFillRecords}); });
    CRUCIBLE_TEST_ASSERT(kTest, try_op(0x500).is_none() && "the log had room for the op");
    TraceRing::Entry drained{};
    CRUCIBLE_TEST_ASSERT(kTest, drain_meta_start(ring, drained) == MetaIndex{MetaLog::DEFAULT_CAPACITY});
    CRUCIBLE_TEST_ASSERT(kTest, drained.schema_hash == crucible::SchemaHash{0x500});

    log.with_producer(
        [records = crucible::mint_checked_meta_run(run.view().window(0, kFillRecords - 2).expect("a part of the run"))](
            MetaLog::Producer& end) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, MetaLog::try_append(end, records).is_valid());
        });
    CRUCIBLE_TEST_ASSERT(kTest, !record(ring, log, entry_with_two_tensors(0x501), metas));
    CRUCIBLE_TEST_ASSERT(kTest, ring_produced(ring) == 1 && refused_ops() == 1 && has_gap_at_the_head(ring));
}

// The counts of what the producer side of a rig took and refused.
struct ProducedCounts {
    uint64_t entries = 0;
    uint64_t records = 0;
    crucible::TailRecord tails{};
    uint64_t refused_ops = 0;
    uint64_t refused_records = 0;

    [[nodiscard]] bool operator==(ProducedCounts const&) const noexcept = default;
};

[[nodiscard]] ProducedCounts counts_of(crucible::test::TraceRig& rig) {
    return ProducedCounts{.entries = rig.ring_total_produced(),
                          .records = rig.log_total_produced().raw(),
                          .tails = rig.tails_produced(),
                          .refused_ops = rig.log_view()->refused_ops(),
                          .refused_records = rig.log_view()->refused_records()};
}

// The tail of an op of one data scalar past its inline slots.
[[nodiscard]] crucible::ScalarTail tail_of_one_scalar() {
    crucible::ScalarTail tail{};
    CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(17, 5, crucible::ScalarType2::INT));
    return tail;
}

// Records one op of two records with its tail.
[[nodiscard]] bool record_tailed(crucible::test::TraceRig& rig, uint64_t schema) {
    const OpMetas metas{};
    return crucible::test::with_synthetic_op(
        entry_with_two_tensors(schema), metas, 2,
        [&rig](crucible::ValidatedOp const& op) { return rig.record_tailed(op, tail_of_one_scalar()); });
}

// An op with a tail goes into the trace ring, the log and the tail ring, or
// into none of them.  A full trace ring and a full tail ring each refuse it
// before any write, so each count stays as it was.
void test_full_ring_refuses_an_op_with_a_tail() {
    crucible::test::TraceRig rig{};
    CRUCIBLE_TEST_ASSERT(kTest, record_tailed(rig, 0x600));
    const ProducedCounts one_op = counts_of(rig);
    CRUCIBLE_TEST_ASSERT(
        kTest, (one_op == ProducedCounts{.entries = 1, .records = 2, .tails = crucible::TailRecord{uint64_t{1}}}));
    while (rig.append_entry(entry_with_two_tensors(0x610))) {}
    const ProducedCounts full = counts_of(rig);
    CRUCIBLE_TEST_ASSERT(kTest, full.entries == TraceRing::CAPACITY);
    CRUCIBLE_TEST_ASSERT(kTest, !record_tailed(rig, 0x620) && "a full trace ring took an op with a tail");
    CRUCIBLE_TEST_ASSERT(kTest, counts_of(rig) == full && "a refused op with a tail left a part of itself");
}

void test_full_tail_ring_refuses_the_op() {
    crucible::test::TraceRig rig{};
    while (rig.append_tail(tail_of_one_scalar())) {}
    const ProducedCounts full = counts_of(rig);
    CRUCIBLE_TEST_ASSERT(kTest,
                         (full == ProducedCounts{.tails = crucible::TailRecord{uint64_t{MetaLog::TAIL_CAPACITY}}}));
    CRUCIBLE_TEST_ASSERT(kTest, !record_tailed(rig, 0x700) && "a full tail ring took an op with a tail");
    CRUCIBLE_TEST_ASSERT(kTest, counts_of(rig) == full && "a refused op with a tail left a part of itself");
}

// A full log refuses an op with a tail as a whole: no entry and no tail go in, and the log
// counts one refused op.
void test_full_log_refuses_an_op_with_a_tail() {
    crucible::test::TraceRig rig{};
    const ::fixy::HeapArray<crucible::TensorMeta> run = ::fixy::mint_heap_array(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<crucible::TensorMeta>::constant<kFillRecords>(),
        crucible::TensorMeta{});
    for (uint32_t i = 0; i < MetaLog::DEFAULT_CAPACITY / kFillRecords; ++i)
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_metas(run.view()).is_valid());
    CRUCIBLE_TEST_ASSERT(kTest, !record_tailed(rig, 0x800) && "a full log took an op with a tail");
    CRUCIBLE_TEST_ASSERT(
        kTest, (counts_of(rig)
                == ProducedCounts{.records = MetaLog::DEFAULT_CAPACITY, .refused_ops = 1, .refused_records = 2}));
}

}  // namespace

int main() {
    test_full_ring_leaves_no_record_in_the_log();
    test_op_with_no_records_takes_no_index();
    test_op_names_the_records_it_appended();
    test_full_log_refuses_the_whole_op();
    test_full_ring_refuses_an_op_with_a_tail();
    test_full_tail_ring_refuses_the_op();
    test_full_log_refuses_an_op_with_a_tail();
    return 0;
}
