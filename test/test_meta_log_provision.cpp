// The memory of the metadata log: the segments that a new log makes resident, the lead of the
// provisioner, a late provisioner, the segments that a small program uses again, the pages
// that a log at rest gives back, the provisioner and the give-back beside a writer on a
// second thread, a run across two segments that do not follow each other, and the looks of
// the publish stage during a large build.  The tests of the append, the release and the tail
// ring are in test_meta_log.cpp, and the check file of crucible/LogKeeper.h has the decisions
// of the stage.

#include <crucible/BackgroundThread.h>
#include <crucible/MetaLog.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include "filtered_call.h"
#include "foundation/limited_child.h"
#include "foundation/smaps_record.h"
#include "test_harness.h"
#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace crucible;

// The smallest log, and its segments.
constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
constexpr uint64_t kSegmentBytes = kSegment * sizeof(TensorMeta);
constexpr uint64_t kCapacity = MetaLog::MIN_CAPACITY;
constexpr uint64_t kSegments = kCapacity / kSegment;
constexpr ::fixy::ByteCount kBudget{kCapacity * sizeof(TensorMeta)};

// A log with free segments past the largest lead of the provisioner.
constexpr uint64_t kLargeSegments = 4 * kSegments;
constexpr ::fixy::ByteCount kLargeBudget{kLargeSegments * kSegmentBytes};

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

// Appends the batches from next up to end, and moves next there.
static void append_to(crucible::test::OpenLog& log, uint64_t& next, uint64_t end) {
    for (; next < end; next += kProvisionBatch) {
        const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
        CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_meta_run(batch.view())) == MetaIndex{next});
    }
}

// The steps of the provisioner until none finds work.
[[nodiscard]] static uint64_t count_provision_steps(crucible::test::OpenLog& log) {
    uint64_t steps = 0;
    while (log.provision_step())
        ++steps;
    return steps;
}

// The steps of a log at rest until none finds work.
[[nodiscard]] static uint64_t count_give_back_steps(crucible::test::OpenLog& log) {
    uint64_t steps = 0;
    while (log.give_back_step())
        ++steps;
    return steps;
}

// The memory of the process (anonymous_bytes_held of foundation/smaps_record.h).
[[nodiscard]] static uint64_t held_bytes() { return crucible::test::anonymous_bytes_held(kTest); }

// The free segments that the provisioner holds for a producer that appends.  A host that gives no
// huge page gets the most.
[[nodiscard]] static uint64_t wanted_of(crucible::test::OpenLog& log) {
    return log.has_small_pages() ? MetaLog::MOST_READY : MetaLog::RECORD_READY;
}

// The constructor makes the segments of the start resident, so a producer that starts before the
// first run of the provisioner takes no page fault.  That run then finds no work on a host with
// huge pages.
static void test_a_new_log_holds_the_segments_of_the_start() {
    const uint64_t before = held_bytes();
    crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget};
    const uint64_t built = held_bytes();
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == MetaLog::START_READY);
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == wanted_of(log) - MetaLog::START_READY);
    const uint64_t provisioned = held_bytes();
    // A sanitizer adds pages of its own, so the upper limits are far from the segments, and far
    // from the 128 segments of the log.
    CRUCIBLE_TEST_ASSERT(kTest, built - before >= MetaLog::START_READY * kSegmentBytes
                                    && built - before < 2 * MetaLog::START_READY * kSegmentBytes);
    CRUCIBLE_TEST_ASSERT(kTest, provisioned - built < (wanted_of(log) - MetaLog::START_READY + 1) * kSegmentBytes);
    // A producer that writes them takes no page fault there, so no segment is late.
    uint64_t next = 0;
    append_to(log, next, MetaLog::START_READY * kSegment);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0 && log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_a_new_log_holds_the_segments_of_the_start: PASSED (built {} KiB, then {} KiB)\n",
                        (built - before) >> 10, (provisioned - built) >> 10);
}

// The provisioner holds RECORD_READY free segments for a producer that appends.  Each run that finds
// less than half of them left doubles the count, up to MOST_READY.  A run after a rest does not.
static void test_the_lead_follows_the_producer() {
    constexpr uint64_t kReady = MetaLog::RECORD_READY;
    crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget};
    static_cast<void>(count_provision_steps(log));
    uint64_t next = 0;
    append_to(log, next, kProvisionBatch);
    // The producer holds one of the segments of the start, so the provisioner makes one more.
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 1 && log.ready_segments() == wanted_of(log));
    if (!log.has_small_pages()) {
        // A producer that leaves half of them gets the others back, and the count stays.
        append_to(log, next, kReady / 2 * kSegment + kProvisionBatch);
        CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == kReady / 2 && log.ready_segments() == kReady);
        // A producer that leaves fewer than half is faster than the steps.
        append_to(log, next, (kReady + 1) * kSegment + kProvisionBatch);
        CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == kReady / 2 + 1 + kReady);
        CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == 2 * kReady && log.late_segments() == 0);
        // The producer takes the doubled lead and one segment without pages.
        append_to(log, next, (3 * kReady + 2) * kSegment + kProvisionBatch);
        CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == MetaLog::MOST_READY);
    }
    // The reader releases its segments with their pages, so the provisioner has no work.
    log.release_to(MetaIndex{next - kProvisionBatch});
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 0);
    // A log at rest keeps one ready segment, and the next append gets the first lead again.
    static_cast<void>(count_give_back_steps(log));
    append_to(log, next, next + kProvisionBatch);
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == wanted_of(log) - MetaLog::REST_READY);
    CRUCIBLE_TEST_ASSERT(kTest, log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_the_lead_follows_the_producer: PASSED\n");
}

// A kernel that refuses the advice for huge pages gives small ones.  A step then takes longer than a
// producer with no pause needs for a segment, so the log holds MOST_READY segments from the first run
// of the provisioner on.  At rest it gives them back, and the next append brings them again.
static void require_the_most_segments_with_small_pages(LogPages pages) {
    crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget, pages};
    CRUCIBLE_TEST_ASSERT(kTest, log.has_small_pages() && log.ready_segments() == MetaLog::START_READY);
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == MetaLog::MOST_READY - MetaLog::START_READY);
    uint64_t next = 0;
    append_to(log, next, (MetaLog::MOST_READY + 1) * kSegment);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 1);
    for (uint64_t position = 0; position < next; position += 7)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == MetaLog::MOST_READY);
    log.release_to(MetaIndex{next});
    static_cast<void>(count_give_back_steps(log));
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == MetaLog::REST_READY && count_provision_steps(log) == 0);
    append_to(log, next, next + kProvisionBatch);
    // A step of a thread with other work stops at BESIDE_READY segments, and so does one beside a large
    // build, also with a lead.
    while (log.provision_step(::fixy::ElementCount{0}, crucible::ProvisionerLoad::busy)) {}
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == MetaLog::BESIDE_READY);
    CRUCIBLE_TEST_ASSERT(kTest, !log.provision_step(::fixy::ElementCount{MetaLog::MOST_READY * kSegment},
                                                    crucible::ProvisionerLoad::beside_build));
    // The steps of the provisioner after its work go on to the most.
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == MetaLog::MOST_READY - MetaLog::BESIDE_READY);
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == MetaLog::MOST_READY && log.populate_refusals() == 0);
}

namespace fp = ::fixy::process;

// The exit of a child that the host gives no filter.
constexpr uint8_t kNoFilter = 7;

// Runs the body in a child whose kernel refuses the call.  True when the body ran, and false when the
// host refuses a filter.
template <class Body>
[[nodiscard]] static bool run_with_refused(crucible::test::FilteredCall const& call, Body const& body) {
    const auto run = [call, body]() noexcept {
        if (!crucible::test::filter_call(call)) fp::exit_now(kTest, kNoFilter);
        body();
    };
    fp::Child child = fp::spawn_child(kTest, run).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return false;
    }
    crucible::test::require_clean_exit(kTest, report);
    return true;
}

static void test_a_host_with_small_pages_holds_the_most_segments() {
    constexpr uint32_t kAdviseHugePage = 14;
    // The pages that the caller states, and pages that the kernel does not give.
    require_the_most_segments_with_small_pages(LogPages::small);
    const bool has_run =
        run_with_refused({.call = crucible::test::FilteredSyscall::madvise,
                          .argument = crucible::test::CallArgument::third,
                          .value = kAdviseHugePage,
                          .error = ::fixy::some(::foundation::os::Errno::einval)},
                         []() noexcept { require_the_most_segments_with_small_pages(LogPages::huge); });
    if (has_run) ::fixy::check::pass(kTest, "  test_a_host_with_small_pages_holds_the_most_segments: PASSED\n");
}

#if defined(__x86_64__)
// A host can refuse the question for the node of a page, and that tells nothing about the size of the
// page.  The log then holds the segments of a host with huge pages.
static void test_a_refused_question_tells_no_small_page() {
    const bool has_run = run_with_refused({.call = crucible::test::FilteredSyscall::move_pages,
                                           .mask = 0,
                                           .error = ::fixy::some(::foundation::os::Errno::eperm)},
                                          []() noexcept {
                                              crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget, LogPages::huge};
                                              CRUCIBLE_TEST_ASSERT(kTest, !log.has_small_pages());
                                              CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 0);
                                          });
    if (has_run) ::fixy::check::pass(kTest, "  test_a_refused_question_tells_no_small_page: PASSED\n");
}
#endif

// A caller that knows the records that come beside a build gives their count.  The step then wants the
// whole segments of that count, when they are more than the count of the log, and at most half of the log.
// A step with no such count wants no more than the log, and it takes no segment back.  Before a build, a
// log with huge pages follows no lead.
static void test_a_known_lead_gets_its_segments() {
    crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget};
    constexpr uint64_t kHalf = kLargeSegments / 2;
    constexpr uint64_t kKnown = MetaLog::MOST_READY + 5;
    const uint64_t first = log.ready_segments() + count_provision_steps(log);
    const auto count_steps_to = [&log](uint64_t records) noexcept {
        uint64_t steps = 0;
        while (log.provision_step(::fixy::ElementCount{records}, crucible::ProvisionerLoad::beside_build))
            ++steps;
        return steps;
    };
    // The test after this one has the rule of a log with small pages.
    if (log.has_small_pages()) return;
    CRUCIBLE_TEST_ASSERT(kTest, count_steps_to(kSegment) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !log.provision_step(::fixy::ElementCount{kKnown * kSegment}));
    CRUCIBLE_TEST_ASSERT(kTest, count_steps_to(kKnown * kSegment + kSegment / 2) == kKnown - first);
    CRUCIBLE_TEST_ASSERT(kTest, count_steps_to(0) == 0 && log.ready_segments() == kKnown);
    CRUCIBLE_TEST_ASSERT(kTest, count_steps_to(::fixy::max_of<uint64_t>) == kHalf - kKnown);
    // A producer that fills the lead finds each segment with pages.
    uint64_t next = 0;
    append_to(log, next, kHalf * kSegment);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0 && log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_a_known_lead_gets_its_segments: PASSED\n");
}

// With small pages, the pages of the lead come before the build, one segment for each step in which the
// producer went on.  A producer that stands still gets no page of the lead.
static void test_small_pages_come_before_a_build() {
    crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget, LogPages::small};
    static_cast<void>(count_provision_steps(log));
    uint64_t next = 0;
    // The steps of an idle provisioner, with one batch of the producer before each of them.
    const auto follow = [&log, &next](uint64_t records) {
        do {
            append_to(log, next, next + kProvisionBatch);
        } while (log.provision_step(::fixy::ElementCount{records}));
    };
    constexpr uint64_t kKnown = MetaLog::MOST_READY + 5;
    follow(kKnown * kSegment);
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == kKnown);
    CRUCIBLE_TEST_ASSERT(kTest, !log.provision_step(::fixy::ElementCount{::fixy::max_of<uint64_t>}));
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == kKnown);

    constexpr uint64_t kMost = kLargeSegments / 2;
    follow(kMost * kSegment);
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == kMost);
    append_to(log, next, kMost * kSegment);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0 && log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_small_pages_come_before_a_build: PASSED\n");
}

// The provisioner starts at the first tail.  It holds as many free segments of tails as the producer
// holds, and one more, up to the whole ring.  So the tails cost a program without them no memory.
static void test_the_tails_get_pages_ahead_of_the_producer() {
    constexpr uint64_t kTails = MetaLog::TAIL_SEGMENT;
    constexpr uint64_t kTailSegments = MetaLog::TAIL_CAPACITY / kTails;
    crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget};
    static_cast<void>(count_provision_steps(log));
    uint64_t written = 0;
    const auto write_to = [&log, &written](uint64_t end) {
        for (; written < end; ++written)
            CRUCIBLE_TEST_ASSERT(kTest, log.try_append_tail(ScalarTail{}));
    };
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 0);
    write_to(1);
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 2);
    // The producer holds four segments and wants five more.  Two of them stood ready before, and it took them.
    write_to(3 * kTails + 1);
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 5);
    // Past the half of the ring, each free segment gets its pages.
    write_to((kTailSegments - 8) * kTails + 1);
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 7);
    log.release_tails_to(TailRecord{written});
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 0 && log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_the_tails_get_pages_ahead_of_the_producer: PASSED\n");
}

// A log whose provisioner never runs.  The producer writes past the segments of the start with no
// refusal, and the log counts each segment that it took without pages.  The log refuses a
// record only at its capacity, which its budget gives.  A second lap takes the released
// segments, which have pages, and each record of it reads back with its own values.
static void test_late_provisioner_refuses_only_at_the_budget() {
    crucible::test::OpenLog log{MetaIndex{0}, kBudget};
    CRUCIBLE_TEST_ASSERT(kTest, log.capacity() == kCapacity);
    uint64_t next = 0;
    append_to(log, next, MetaLog::START_READY * kSegment);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0);
    append_to(log, next, MetaLog::START_READY * kSegment + kProvisionBatch);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 1);

    append_to(log, next, kCapacity);
    constexpr uint64_t kLate = kSegments - MetaLog::START_READY;
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == kLate);
    CRUCIBLE_TEST_ASSERT(kTest, log.refused_ops() == 0 && log.refused_records() == 0);
    const ::fixy::FixedArray<TensorMeta, kProvisionBatch> past = batch_at(kCapacity);
    CRUCIBLE_TEST_ASSERT(kTest, !log.try_append(mint_meta_run(past.view())).is_valid());
    CRUCIBLE_TEST_ASSERT(kTest, log.refused_ops() == 1 && log.refused_records() == kProvisionBatch);
    for (uint64_t position = 0; position < kCapacity; position += 7)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));

    log.release_to(MetaIndex{kCapacity});
    append_to(log, next, 2 * kCapacity);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == kLate);
    for (uint64_t position = kCapacity; position < 2 * kCapacity; ++position)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
    ::fixy::check::pass(kTest, "  test_late_provisioner_refuses_only_at_the_budget: PASSED\n");
}

// The reader keeps up with the producer over three laps of the log, so the log needs only the
// segment of the producer and the lead of the provisioner.  Each segment that ever had pages is
// one of these: the free ones with pages, and the one that the producer holds.
static void test_a_small_program_uses_its_segments_again() {
    crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget};
    uint64_t next = 0;
    while (next < 3 * kLargeSegments * kSegment) {
        append_to(log, next, next + 8 * kProvisionBatch);
        for (uint64_t position = next - 8 * kProvisionBatch; position < next; position += 5)
            CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
        log.release_to(MetaIndex{next});
        log.provision();
    }
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() <= wanted_of(log) + 1 && "a small program walked through the log");
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 0);
    ::fixy::check::pass(kTest, "  test_a_small_program_uses_its_segments_again: PASSED\n");
}

// A spike fills the log, and the reader releases all but the last batch.  The log at rest then
// gives back each free segment but one.  The records that the reader did not release keep
// their values, and a later lap reads back with its own.
static void test_a_log_at_rest_gives_its_pages_back() {
    crucible::test::OpenLog log{MetaIndex{0}, kBudget};
    uint64_t next = 0;
    append_to(log, next, kCapacity);
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) != 0);
    log.release_to(MetaIndex{kCapacity - kProvisionBatch});
    const uint64_t spike = held_bytes();
    // The producer holds one segment, and the log holds one ready one.
    CRUCIBLE_TEST_ASSERT(kTest, count_give_back_steps(log) != 0);
    const uint64_t rest = held_bytes();
    CRUCIBLE_TEST_ASSERT(kTest, rest + (kSegments - 4) * kSegmentBytes < spike && "the log gave back too few pages");
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == MetaLog::REST_READY);
    CRUCIBLE_TEST_ASSERT(kTest, count_provision_steps(log) == 0 && "a log at rest makes no segment resident");
    for (uint64_t position = kCapacity - kProvisionBatch; position < kCapacity; ++position)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));

    while (next < 2 * kCapacity) {
        const uint64_t first = next;
        append_to(log, next, next + kSegment);
        for (uint64_t position = first; position < next; ++position)
            CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
        log.release_to(MetaIndex{next - kProvisionBatch});
    }
    ::fixy::check::pass(kTest, "  test_a_log_at_rest_gives_its_pages_back: PASSED ({} MiB went back)\n",
                        (spike - rest) >> 20);
}

// A huge page of the start also holds a part of a segment that nothing used.  A log at rest gives
// that part back too, so it holds the pages of REST_READY segments and no others.  The same holds
// after a lead that ends in the middle of a huge page.  The test writes no record, because a
// sanitizer keeps pages of its own for each byte that a program writes.
static void test_a_log_at_rest_keeps_no_part_of_a_huge_page() {
    const uint64_t before = held_bytes();
    crucible::test::OpenLog log{MetaIndex{0}, kLargeBudget};
    // Pages of the process that the log does not hold, which is less than a part of a huge page.
    constexpr uint64_t kOthers = 320 * 1024;
    // One step gives a whole unit of 2 MiB back, so the unit can take a huge page again.  A host with
    // other pages takes one step for each segment.
    constexpr uint64_t kGiven = MetaLog::START_READY - MetaLog::REST_READY;
    const uint64_t steps = count_give_back_steps(log);
    CRUCIBLE_TEST_ASSERT(kTest, steps != 0 && steps <= kGiven && log.ready_segments() == MetaLog::REST_READY);
#if defined(__x86_64__)
    CRUCIBLE_TEST_ASSERT(kTest, steps <= kGiven / 2 && "the units did not go back whole");
#endif
    const uint64_t rest = held_bytes();
    CRUCIBLE_TEST_ASSERT(kTest, rest < before + MetaLog::REST_READY * kSegmentBytes + kOthers
                                    && "a part of a huge page of the start stayed");

    constexpr uint64_t kLead = MetaLog::START_READY + 1;
    while (log.provision_step(::fixy::ElementCount{kLead * kSegment}, crucible::ProvisionerLoad::beside_build)) {}
    // With small pages a lead gets fewer segments.
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == kLead || log.has_small_pages());
    const uint64_t ahead = held_bytes();
    static_cast<void>(count_give_back_steps(log));
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == MetaLog::REST_READY);
    const uint64_t after = held_bytes();
    CRUCIBLE_TEST_ASSERT(kTest, after < rest + kOthers && "a part of a huge page of the lead stayed");
    ::fixy::check::pass(
        kTest, "  test_a_log_at_rest_keeps_no_part_of_a_huge_page: PASSED ({} KiB, {} KiB ahead, then {} KiB)\n",
        (rest - before) >> 10, (ahead - before) >> 10, (after - before) >> 10);
}

// A reset frees the segment of each live record.  A segment that a reset loses is missing
// later, and the producer then finds no free one.
static void test_a_reset_frees_each_segment() {
    crucible::test::OpenLog log{MetaIndex{0}, kBudget};
    for (uint64_t round = 0; round < 3 * kSegments; ++round) {
        uint64_t next = 0;
        append_to(log, next, (round % 5 + 1) * kSegment + round % 3 * kProvisionBatch);
        if (round % 2 == 0) log.release_to(MetaIndex{next / 2});
        log.reset();
    }
    uint64_t next = 0;
    append_to(log, next, kCapacity);
    for (uint64_t position = 0; position < kCapacity; position += 11)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
    ::fixy::check::pass(kTest, "  test_a_reset_frees_each_segment: PASSED\n");
}

// The producer appends four laps of the log while the consumer copies each batch, checks each
// record of the copy, releases it, runs the provisioner, and gives the pages back after each
// some batches, as the publish stage does for a log at rest.  A slot whose pages went back
// too early reads zero bytes, so the check of each record finds it.  The tsan preset runs the
// test.
static void test_give_back_while_the_producer_appends() {
    constexpr uint64_t kRecords = 4 * kCapacity;
    crucible::test::OpenLog log{MetaIndex{0}, kBudget};

    auto producer = [&log] noexcept {
        for (uint64_t next = 0; next < kRecords;) {
            const ::fixy::FixedArray<TensorMeta, kProvisionBatch> batch = batch_at(next);
            if (log.try_append(mint_meta_run(batch.view())).is_valid()) [[likely]]
                next += kProvisionBatch;
            else
                CRUCIBLE_SPIN_PAUSE;
        }
    };

    ::fixy::Atomic<uint64_t> given_back{0};
    auto consumer = [&log, &given_back] noexcept {
        auto const& log_read = log;
        uint64_t batches = 0;
        uint64_t steps = 0;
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
            if (++batches % 96 == 0) steps += count_give_back_steps(log);
            if (batches % 8 == 0) log.provision();
        }
        given_back.store_release(steps);
    };

    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the producer appends while the log gives pages back on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
        .expect("the thread door starts the producer and the consumer");
    CRUCIBLE_TEST_ASSERT(kTest, given_back.load_acquire() != 0 && log.populate_refusals() == 0);
    ::fixy::check::pass(kTest, "  test_give_back_while_the_producer_appends: PASSED ({} segments, {} late)\n",
                        given_back.load_acquire(), log.late_segments());
}

// Records an op with Records records of a program that runs iterations of period ops.
template <uint32_t Records>
static void record_op_of(crucible::test::TraceRig& rig, uint64_t op, uint64_t period) noexcept {
    ::fixy::FixedArray<TensorMeta, Records> records{};
    for (const auto index : records.indices())
        records.set(index, crucible::test::synthetic_meta(SyntheticAddress{(index.raw() + 1) << 16}));
    TraceRing::Entry entry{};
    entry.schema_hash = SchemaHash{0x1000 + op % period};
    entry.shape_hash = ShapeHash{0x9000 + op % period};
    entry.num_inputs = Records - 1;
    entry.num_outputs = 1;
    while (!crucible::test::with_synthetic_op(entry, records, Records,
                                              [&rig](ValidatedOp const& valid) noexcept { return rig.record(valid); }))
        CRUCIBLE_SPIN_PAUSE;
}

// Records ops of a period with Records records each until the publish stage looks one time more.
template <uint32_t Records>
static void record_until_a_look(crucible::test::TraceRig& rig, BackgroundThread const& bt, uint64_t period) noexcept {
    constexpr auto kNondet = ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest);
    const uint64_t looks = bt.log_looks(kNondet);
    for (uint64_t op = 0; bt.log_looks(kNondet) == looks; ++op)
        record_op_of<Records>(rig, op, period);
}

// The publish stage looks at the log by itself while the build stage makes a large region.  The
// records and the ops of a region make it large: regions of 2,048 ops with one record each give
// no look.  Regions of 2,048 ops with 32 records each do, and so do regions of 20,000 ops with one
// record each, which have fewer records than the limit.  A program records until a look comes.  A
// build stage that tells of no build, and a publish stage that does not hear it, give none, and
// the test then ends at its time limit.  When the stages share their cores, the publish stage makes
// no page beside a build, so it gives no look at all.
static void test_the_publish_stage_looks_during_a_large_build() {
    constexpr auto kNondet = ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest);
    crucible::test::TraceRig rig{};
    crucible::with_background_thread(
        kTest.cap().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig, kNondet](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
            for (uint64_t op = 0; op < 5 * 2048; ++op)
                record_op_of<1>(rig, op, 2048);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() != 0 && bt.log_looks(kNondet) == 0);
            if (!bt.has_core_for_each_stage()) {
                const uint64_t built = bt.works_built();
                for (uint64_t op = 0; op < 5 * 2048; ++op)
                    record_op_of<32>(rig, op, 2048);
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() != built && bt.log_looks(kNondet) == 0);
                static_cast<void>(std::move(running).stop());
                return;
            }
            record_until_a_look<32>(rig, bt, 2048);
            // The last regions of the program before have their looks behind them after a flush.
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            record_until_a_look<1>(rig, bt, 20000);
            static_cast<void>(std::move(running).stop());
        });
    ::fixy::check::pass(kTest, "  test_the_publish_stage_looks_during_a_large_build: PASSED\n");
}

// The parts in which the log lends its records from start up to end, for a walk that ends after the
// part number last.
[[nodiscard]] static uint64_t count_parts(crucible::test::OpenLog const& log, uint64_t start, uint64_t end,
                                          uint64_t last = ::fixy::max_of<uint64_t>) {
    const PublishedRun run =
        mint_published_run(log.view(), MetaIndex{start}, MetaIndex{end}).expect("the log holds the run");
    uint64_t parts = 0;
    const bool is_whole = log.view()->walk_run(run, [&parts, last](::fixy::View<TensorMeta const>) noexcept {
        ++parts;
        return parts < last;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_whole == (parts < last));
    return parts;
}

// A run of 64 records passes the border from the third turn to the fourth one.  The reader
// released the first two turns, so the fourth one takes the segment of the first turn again, and
// that is not the memory after the third segment.  Each record of the run reads back, from the
// log and from a copy of the run.  A release of a part of a turn frees no segment.  A run through
// neighbor segments is one part, and this one has two.
static void test_a_run_goes_on_in_a_segment_elsewhere() {
    crucible::test::OpenLog log{MetaIndex{0}, kBudget};
    constexpr uint64_t kHalf = kProvisionBatch / 2;
    const ::fixy::FixedArray<TensorMeta, kProvisionBatch> first = batch_at(0);
    CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_checked_meta_run(first.view().prefix_up_to(kHalf))).is_valid());
    uint64_t next = kHalf;
    append_to(log, next, 3 * kSegment - kHalf);
    CRUCIBLE_TEST_ASSERT(kTest, count_parts(log, 7, next) == 1 && "the producer took its segments in their order");
    const std::size_t ready = log.ready_segments();
    log.release_to(MetaIndex{kSegment - 1});
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == ready && "a turn ended before its last record");
    log.release_to(MetaIndex{2 * kSegment});
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == ready + 2);

    const uint64_t start = next;
    append_to(log, next, next + kProvisionBatch);
    CRUCIBLE_TEST_ASSERT(kTest, start < 3 * kSegment && next > 3 * kSegment && "the run passes no border");
    CRUCIBLE_TEST_ASSERT(kTest, count_parts(log, start, next) == 2 && count_parts(log, 2 * kSegment, next) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, count_parts(log, start, next, 1) == 1 && "a walk goes on after its last part");
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == ready + 1);
    for (uint64_t position = 2 * kSegment; position < next; ++position)
        CRUCIBLE_TEST_ASSERT(kTest, holds_its_values(log, position));
    auto const& log_read = log;
    ::fixy::FixedArray<TensorMeta, kProvisionBatch> const copied =
        ::fixy::build_fixed_array<TensorMeta, kProvisionBatch>(
            [&log_read, start](auto run) noexcept { log_read.copy_run(MetaIndex{start}, std::move(run)); });
    uint64_t position = start;
    for (const TensorMeta& record : copied.view()) {
        CRUCIBLE_TEST_ASSERT(kTest, record.data_ptr == mint_synthetic_data_ptr(SyntheticAddress{(position + 1) << 16}));
        ++position;
    }
    ::fixy::check::pass(kTest, "  test_a_run_goes_on_in_a_segment_elsewhere: PASSED\n");
}

// The producer fills the segments of the constructor and writes one batch into a segment without
// pages.  A reset then frees them.  Only the full ones are ready, and the producer that takes the
// other one again counts it as late.
static void test_a_reset_makes_no_empty_segment_ready() {
    constexpr uint64_t kFull = MetaLog::START_READY * kSegment;
    crucible::test::OpenLog log{MetaIndex{0}, kBudget};
    uint64_t next = 0;
    append_to(log, next, kFull + kProvisionBatch);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 1 && log.ready_segments() == 0);
    log.reset();
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == MetaLog::START_READY);
    next = 0;
    append_to(log, next, kFull + kProvisionBatch);
    CRUCIBLE_TEST_ASSERT(kTest, log.late_segments() == 2);
    ::fixy::check::pass(kTest, "  test_a_reset_makes_no_empty_segment_ready: PASSED\n");
}

// The tests that count the steps of the provisioner.
static void run_the_counting_tests() noexcept {
    // The first count takes the pages of its own text.
    static_cast<void>(held_bytes());
    test_a_new_log_holds_the_segments_of_the_start();
    test_the_lead_follows_the_producer();
    test_a_known_lead_gets_its_segments();
    test_small_pages_come_before_a_build();
    test_the_tails_get_pages_ahead_of_the_producer();
    test_late_provisioner_refuses_only_at_the_budget();
    test_a_small_program_uses_its_segments_again();
    test_a_log_at_rest_gives_its_pages_back();
    test_a_log_at_rest_keeps_no_part_of_a_huge_page();
    test_a_reset_frees_each_segment();
    test_a_run_goes_on_in_a_segment_elsewhere();
    test_a_reset_makes_no_empty_segment_ready();
}

int main() {
    test_a_host_with_small_pages_holds_the_most_segments();
#if defined(__x86_64__)
    test_a_refused_question_tells_no_small_page();
    // A host with little free memory gives a small page at any step, and the log then holds more
    // segments.  A child whose kernel refuses the question for the page has one count on each host.
    static_cast<void>(run_with_refused({.call = crucible::test::FilteredSyscall::move_pages,
                                        .mask = 0,
                                        .error = ::fixy::some(::foundation::os::Errno::eperm)},
                                       run_the_counting_tests));
#else
    run_the_counting_tests();
#endif
    test_give_back_while_the_producer_appends();
    test_the_publish_stage_looks_during_a_large_build();
    ::fixy::check::pass(kTest, "test_meta_log_provision: each group passed\n");
    return 0;
}
