// The provisioner and the trim of the metadata log: the first segments that a
// new log makes resident, a late provisioner, a trim after a spike, and the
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

// A new log makes its first FIRST_SEGMENTS segments resident itself, before
// any provisioner runs.  A producer that writes each record of them takes no
// segment that the provisioner then counts late.
static void test_first_segments_are_resident_at_the_start() {
    constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kCapacity = 8 * kSegment;
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};
    for (uint64_t next = 0; next < MetaLog::FIRST_SEGMENTS * kSegment; next += kProvisionBatch) {
        const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
        CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_meta_run(batch.view())) == MetaIndex{next});
    }
    log.provision();
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0 && log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_first_segments_are_resident_at_the_start: PASSED\n");
}

// A log of four segments whose provisioner runs only when the test calls it.
// The producer writes past the FIRST_SEGMENTS resident segments with no
// refusal.  The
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

    // The constructor made the segments 0 to 2 resident, and the producer
    // reaches the segment 3 before the provisioner runs.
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
static void test_provision_while_the_producer_wraps() {
    constexpr uint64_t kCapacity = 4 * MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kRecords = 2 * kCapacity;
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{kCapacity * sizeof(TensorMeta)}};

    auto producer = [&log] noexcept {
        for (uint64_t next = 0; next < kRecords;) {
            const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
            if (log.try_append(mint_meta_run(batch.view())).is_valid()) [[likely]]
                next += kProvisionBatch;
            else
                CRUCIBLE_SPIN_PAUSE;
        }
    };

    auto consumer = [&log] noexcept {
        uint64_t next = 0;
        while (next < kRecords) {
            log.provision();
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
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() <= 2);
    ::fixy::check::pass(kTest, "  test_provision_while_the_producer_wraps: PASSED (late_segments={})\n",
                        log.late_segments());
}

int main() {
    test_first_segments_are_resident_at_the_start();
    test_late_provisioner_refuses_only_at_the_budget();
    test_provision_while_the_producer_wraps();
    test_trim_after_a_spike();
    test_trim_while_the_consumer_copies();
    ::fixy::check::pass(kTest, "test_meta_log_provision: 5 groups, all passed\n");
    return 0;
}
