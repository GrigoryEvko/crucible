// The provisioner and the trim of the metadata log: the segment that a new
// log makes resident and the first segments of the first run of the
// provisioner, a late provisioner, a trim after a spike, and the
// provisioner and the trim beside a writer on a second thread.  The tests of
// the append, the release and the tail ring are in test_meta_log.cpp.

#include <crucible/MetaLog.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>

#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace crucible;

// The records of one append in the tests of the provisioner, and the batch of
// count records from the position first.  The data pointer of each record
// encodes its position, so a reader finds a lost or a zero record.
constexpr uint32_t kProvisionBatch = 64;

[[nodiscard]] static ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch_at(uint64_t first) {
    ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch{};
    for (const auto index : batch.indices())
        batch.set(index, crucible::test::synthetic_meta(SyntheticAddress{(first + index.raw() + 1) << 16}));
    return batch;
}

// True when the record at position holds the values of its append.  A record
// of zero bytes fails each test.
[[nodiscard]] static bool holds_its_values(crucible::test::OpenLog const& log, uint64_t position) {
    const TensorMeta record = log.copy_record(MetaIndex{position});
    return record.data_ptr == mint_synthetic_data_ptr(SyntheticAddress{(position + 1) << 16})
        && ::crucible::raw_tensor_dim(record.sizes[0]) == 128 && ::crucible::raw_tensor_dim(record.sizes[1]) == 256
        && record.dtype == ScalarType::Float && record.device_type == DeviceType::CUDA;
}

// A new log makes the segment of its start resident itself, and the first run
// of the provisioner, which the consumer makes at its start, makes the
// PROVISION_LEAD segments after it resident.  A producer that writes each
// record of them takes no segment that the provisioner then counts late.
static void test_first_segments_are_resident_at_the_start() {
    constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kCapacity = 8 * kSegment;
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};
    log.provision();
    for (uint64_t next = 0; next < (MetaLog::PROVISION_LEAD + 1) * kSegment; next += kProvisionBatch) {
        const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
        CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_meta_run(batch.view())) == MetaIndex{next});
    }
    log.provision();
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0 && log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_first_segments_are_resident_at_the_start: PASSED\n");
}

// A log of four segments whose provisioner runs only when the test calls it.
// The producer writes past the resident segments with no refusal.  The
// provisioner then counts each segment that the producer reached first.  The
// log refuses a record only at its capacity, which its budget gives.  A
// second lap writes over each slot, and each record of it reads back with its
// own values, none of them zero.
static void test_late_provisioner_refuses_only_at_the_budget() {
    constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kCapacity = 4 * kSegment;
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};
    CRUCIBLE_TEST_ASSERT(kTest, log.capacity() == kCapacity);
    uint64_t next = 0;
    const auto append_to = [&log, &next](uint64_t end) {
        for (; next < end; next += kProvisionBatch) {
            const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
            CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_meta_run(batch.view())) == MetaIndex{next});
        }
    };

    // The constructor made the segment 0 resident, and the first run of the
    // provisioner the segments 1 and 2.  The producer reaches the segment 3
    // before the provisioner runs again.
    log.provision();
    append_to(3 * kSegment + kProvisionBatch);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0);
    log.provision();
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 1);
    // The kernel of the host takes each populate of a segment that the
    // process can write, so the log counts no refusal.
    CRUCIBLE_TEST_ASSERT(kTest, log.populate_refusals() == 0);

    // The log takes records up to its capacity, and refuses the next.
    append_to(kCapacity);
    CRUCIBLE_TEST_ASSERT(kTest, log.refused_ops() == 0 && log.refused_records() == 0);
    const ::fixy::FixedArray<TensorMeta, kProvisionBatch> past = batch_at(kCapacity);
    CRUCIBLE_TEST_ASSERT(kTest, !log.try_append(mint_meta_run(past.view())).is_valid());
    // The log counts the refused append and its records.
    CRUCIBLE_TEST_ASSERT(kTest, log.refused_ops() == 1 && log.refused_records() == kProvisionBatch);
    log.provision();
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 1);
    for (uint64_t position = 0; position < kCapacity; position += 7)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));

    // A second lap writes over each slot after the release of the first.
    log.release_to(MetaIndex{kCapacity});
    append_to(2 * kCapacity);
    for (uint64_t position = kCapacity; position < 2 * kCapacity; ++position)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
    ::fixy::check::pass(kTest, "  test_late_provisioner_refuses_only_at_the_budget: PASSED\n");
}

// The resident bytes of the process: the second field of /proc/self/statm,
// in pages of 4 KiB.
[[nodiscard]] static uint64_t resident_bytes() {
    ::fixy::FixedText<256> text{};
    CRUCIBLE_TEST_ASSERT(
        kTest, ::foundation::os::read_file(kTest.cap().io, kTest.cap().block, "/proc/self/statm", text).is_ok());
    uint64_t resident = 0;
    uint32_t field = 0;
    for (char const character : text.view()) {
        if (character == ' ') {
            ++field;
        } else if (field == 1 && character >= '0' && character <= '9') {
            resident = resident * 10 + ::fixy::narrow<uint64_t>(character - '0').expect("a digit is at least zero");
        }
    }
    return resident * 4096;
}

// The constructor of a log makes only the segment of its start resident, so
// the thread that creates the log pays the populate of one segment of
// 11 MiB, and not of PROVISION_LEAD more.  The first run of the provisioner
// makes the PROVISION_LEAD segments after it resident.
static void test_constructor_makes_one_segment_resident() {
    constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kSegmentBytes = kSegment * sizeof(TensorMeta);
    constexpr uint64_t kCapacity = 8 * kSegment;
    const uint64_t before = resident_bytes();
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};
    const uint64_t built = resident_bytes();
    log.provision();
    const uint64_t provisioned = resident_bytes();
    CRUCIBLE_TEST_ASSERT(kTest, built - before >= kSegmentBytes && built - before < 2 * kSegmentBytes);
    CRUCIBLE_TEST_ASSERT(kTest, provisioned - built >= MetaLog::PROVISION_LEAD * kSegmentBytes);
    ::fixy::check::pass(kTest, "  test_constructor_makes_one_segment_resident: PASSED (built {} MiB, then {} MiB)\n",
                        (built - before) >> 20, (provisioned - built) >> 20);
}

// Each step of the provisioner makes at most one part of a segment resident,
// so a caller that reads a stop between two steps waits for at most one part.
// The steps of the first run make the PROVISION_LEAD segments after the
// segment of the start resident, POPULATE_PARTS steps for each, and the parts
// together cover each page of them.
static void test_provision_steps_one_part_at_a_time() {
    constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kSegmentBytes = kSegment * sizeof(TensorMeta);
    constexpr uint64_t kCapacity = 8 * kSegment;
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};
    const uint64_t built = resident_bytes();
    uint64_t steps = 0;
    uint64_t last = built;
    while (log.provision_step()) {
        const uint64_t now = resident_bytes();
        CRUCIBLE_TEST_ASSERT(kTest, now - last <= MetaLog::POPULATE_PART_BYTES + 4096);
        last = now;
        ++steps;
    }
    CRUCIBLE_TEST_ASSERT(kTest, steps == MetaLog::PROVISION_LEAD * MetaLog::POPULATE_PARTS);
    CRUCIBLE_TEST_ASSERT(kTest, last - built >= MetaLog::PROVISION_LEAD * kSegmentBytes);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0 && log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_provision_steps_one_part_at_a_time: PASSED ({} steps)\n", steps);
}

// A spike fills a log of eight segments, and the consumer releases all but
// the last batch.  The trim keeps the segment of the tail, the segment of
// the head and the two spare segments, and gives the frames of the other
// four back: the resident bytes fall by about four segments.  A later lap
// writes over each slot, also the trimmed ones, and each record of it reads
// back with its own values.
static void test_trim_after_a_spike() {
    constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kSegments = 8;
    constexpr uint64_t kCapacity = kSegments * kSegment;
    constexpr uint64_t kSegmentBytes = kSegment * sizeof(TensorMeta);
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};
    uint64_t next = 0;
    const auto append_to = [&log, &next](uint64_t end) {
        for (; next < end; next += kProvisionBatch) {
            const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
            CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_meta_run(batch.view())) == MetaIndex{next});
            if (next % kSegment == 0) log.provision();
        }
    };

    // The spike: each slot of the ring holds a record.
    append_to(kCapacity);
    log.release_to(MetaIndex{kCapacity - kProvisionBatch});
    const uint64_t before = resident_bytes();
    CRUCIBLE_TEST_ASSERT(kTest, log.trim() == kSegments - 4);
    const uint64_t after = resident_bytes();
    CRUCIBLE_TEST_ASSERT(kTest, after + 3 * kSegmentBytes < before && "the trim gave back too few frames");
    // The records that the consumer did not release keep their values.
    for (uint64_t position = kCapacity - kProvisionBatch; position < kCapacity; ++position)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));

    // A later lap writes over each slot, with a release after each segment.
    for (uint64_t lap_end = kCapacity + kSegment; lap_end <= 2 * kCapacity; lap_end += kSegment) {
        append_to(lap_end);
        for (uint64_t position = lap_end - kSegment; position < lap_end; ++position)
            CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
        log.release_to(MetaIndex{lap_end - kProvisionBatch});
    }
    ::fixy::check::pass(kTest, "  test_trim_after_a_spike: PASSED (freed {} MiB, late_segments={})\n",
                        (before - after) >> 20, log.late_segments());
}

// The producer appends two laps of a log of eight segments and trims after
// each 32 batches, while the consumer copies each batch, checks each record
// of the copy, releases it and runs the provisioner.  A copy of a slot that a
// trim took reads zero bytes, so the check of each record finds it.  The
// provisioner reads a head that falls behind, and a populate that reached a
// segment of a trim would race its decommit in the kernel: the bound of
// MetaLog::trim keeps the two apart.  The tsan preset runs the test.
static void test_trim_while_the_consumer_copies() {
    constexpr uint64_t kCapacity = 8 * MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kRecords = 2 * kCapacity;
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};
    ::fixy::Atomic<uint64_t, ::fixy::Counter> trimmed{0};

    auto producer = [&log, &trimmed] noexcept {
        uint64_t batches = 0;
        for (uint64_t next = 0; next < kRecords;) {
            const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
            if (log.try_append(mint_meta_run(batch.view())).is_valid()) [[likely]] {
                next += kProvisionBatch;
                if (++batches % 32 == 0) static_cast<void>(trimmed.fetch_add_relaxed(log.trim()));
            } else {
                CRUCIBLE_SPIN_PAUSE;
            }
        }
    };

    auto consumer = [&log] noexcept {
        auto const& log_read = log;
        for (uint64_t next = 0; next < kRecords;) {
            if (log.total_produced().raw() < next + kProvisionBatch) {
                log.provision();
                CRUCIBLE_SPIN_PAUSE;
                continue;
            }
            const MetaIndex start{next};
            ::fixy::FixedArray<TensorMeta, kProvisionBatch> const copied =
                ::fixy::build_fixed_array<TensorMeta, kProvisionBatch>(
                    [&log_read, start](auto run) noexcept { log_read.copy_run(start, std::move(run)); });
            uint64_t position = next;
            for (const TensorMeta& record : copied.view()) {
                CRUCIBLE_TEST_ASSERT(kTest,
                                     record.data_ptr == mint_synthetic_data_ptr(SyntheticAddress{(position + 1) << 16})
                                         && ::crucible::raw_tensor_dim(record.sizes[0]) == 128
                                         && "a copied record lost its values");
                ++position;
            }
            next += kProvisionBatch;
            log.release_to(MetaIndex{next});
            log.provision();
        }
    };

    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the producer trims while the consumer copies on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
        .expect("the thread door starts the producer and the consumer");
    ::fixy::check::pass(kTest, "  test_trim_while_the_consumer_copies: PASSED (trimmed={}, late_segments={})\n",
                        trimmed.load_acquire(), log.late_segments());
}

// The provisioner runs on the thread of the consumer, as the publish stage
// runs it, while the producer writes two laps of a log of four segments.  The
// populate writes no byte, so each record reads back with the values of its
// append.  The tsan preset runs the test.
//
// The producer enters a segment only after a whole run of the provisioner that
// read a head at most PROVISION_LEAD segments before it.  Such a run makes the
// segment resident, so no segment is late, at each schedule of the two threads.
// A populate of a later segment still runs beside the writes of the producer.
// At each border the producer reads the count of the steps of the provisioner,
// so a provisioner that makes no segment resident fails there, with no hang.
static void test_provision_while_the_producer_wraps() {
    constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kSegments = 4;
    constexpr uint64_t kCapacity = kSegments * kSegment;
    constexpr uint64_t kRecords = 2 * kCapacity;
    // The steps that make each segment up to one resident.  The constructor makes
    // the first FIRST_SEGMENTS resident, and the second lap needs no step.
    constexpr auto steps_through = [](uint64_t segment) noexcept {
        return (::fixy::min(segment, kSegments - 1) + 1 - MetaLog::FIRST_SEGMENTS) * MetaLog::POPULATE_PARTS;
    };
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};
    // The steps that the provisioner did, and the head that its last whole run read,
    // plus one.  The consumer writes the two, the steps first.
    ::fixy::Atomic<uint64_t> steps_done{0};
    ::fixy::Atomic<uint64_t> past_head_of_run{0};

    auto producer = [&log, &steps_done, &past_head_of_run, steps_through] noexcept {
        for (uint64_t next = 0; next < kRecords;) {
            const uint64_t segment = next / kSegment;
            if (next % kSegment == 0 && segment >= MetaLog::FIRST_SEGMENTS) {
                const uint64_t least_head = ::fixy::saturating_sub(segment, MetaLog::PROVISION_LEAD) * kSegment;
                while (past_head_of_run.load_acquire() <= least_head)
                    CRUCIBLE_SPIN_PAUSE;
                CRUCIBLE_TEST_ASSERT(kTest, steps_done.load_acquire() >= steps_through(segment)
                                                && "the provisioner left out the segment that the producer enters");
            }
            const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
            if (log.try_append(mint_meta_run(batch.view())).is_valid()) [[likely]]
                next += kProvisionBatch;
            else
                CRUCIBLE_SPIN_PAUSE;
        }
    };

    auto consumer = [&log, &steps_done, &past_head_of_run] noexcept {
        uint64_t next = 0;
        uint64_t steps = 0;
        while (next < kRecords) {
            const uint64_t head = log.total_produced().raw();
            while (log.provision_step())
                ++steps;
            steps_done.store_release(steps);
            past_head_of_run.store_release(head + 1);
            const uint64_t produced = log.total_produced().raw();
            if (produced == next) {
                CRUCIBLE_SPIN_PAUSE;
                continue;
            }
            for (uint64_t position = next; position < produced; ++position)
                CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
            log.release_to(MetaIndex{produced});
            next = produced;
        }
    };

    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the producer and the provisioner share the log on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
        .expect("the thread door starts the producer and the consumer");
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0 && log.populate_refusals() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, steps_done.load_acquire() == steps_through(kSegments - 1));
    ::fixy::check::pass(kTest, "  test_provision_while_the_producer_wraps: PASSED ({} steps)\n",
                        steps_done.load_acquire());
}

int main() {
    test_constructor_makes_one_segment_resident();
    test_provision_steps_one_part_at_a_time();
    test_first_segments_are_resident_at_the_start();
    test_late_provisioner_refuses_only_at_the_budget();
    test_provision_while_the_producer_wraps();
    test_trim_after_a_spike();
    test_trim_while_the_consumer_copies();
    ::fixy::check::pass(kTest, "test_meta_log_provision: 7 groups, all passed\n");
    return 0;
}
