// The build stage of the pipeline copies the records of a work before the
// publish stage releases them.
//
// The detect stage cuts a work, and the floors of the next message pass the
// records of the work.  The build stage copies the records of the work
// (copy_run of MetaLog.h), and it stores a floor with a release after each part of
// the copy and behind it (crucible/CopiedFloors.h).  The publish stage loads the
// floors with an acquire and moves the tail of the log to them, and the
// producer then writes new records into the slots of the work.  So the copy
// comes before the release of the tail, and the release comes before each write
// of the producer into the slots.
//
// The records of the run fill the log two times, so the second lap writes into
// each slot of the first lap.  The callback of the first region holds the
// publish stage until the producer meets a full log.  The producer waits for that
// callback while more records are still to come than the log holds, so it always meets a
// full log.  After that, it writes the second lap only into the slots that each release
// frees, at once.
//
// Each record holds the number of its op and its place in the op, and the
// callsite hash of the entry of each op holds the number of the op.  The
// callback reads the copy of each op of each region: each record must equal
// the record that the producer wrote for the op of the entry.  A copy after the
// release can hold a record of the next lap.
//
// The test runs two programs.  The regions of the first one have no memory plan.
// The regions of the second one have 8,192 slots each, and the publish stage packs
// them in many steps.  It releases the log between two steps, up to the floors that
// the build stage stored, so the producer writes the second lap while a region packs.
// A release past these floors gives the producer records that the build stage did
// not copy.
//
// Before the two programs, one thread copies a run of three parts out of a full log.  It
// releases each part at the tell of the copy and writes the next lap there.  So this case
// does not depend on the timing of the stages.
//
// Under the tsan preset, a release before the copy gives the copy and the
// write of the producer into a copied slot no order, and ThreadSanitizer stops
// the test.  It reports two accesses with no happens-before order, also when
// the two do not overlap in time, so the report does not depend on the
// timing of the copy.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes, and
// which owns Block and Nondet for the flush.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using crucible::BackgroundThread;
using crucible::MetaIndex;
using crucible::MetaLog;
using crucible::TensorMeta;
using crucible::TraceRing;

// Each op holds the most records of a live op, half of them inputs, so the run
// passes the capacity of the log with few ops.
constexpr uint32_t kRecordsPerOp = crucible::kMostLiveRecords;
constexpr uint16_t kInputsPerOp = kRecordsPerOp / 2;
constexpr uint16_t kOutputsPerOp = kRecordsPerOp / 2;

// A program of the test: the ops of one iteration, and the outputs of an op that
// have a data address.  Each of these outputs gets a slot of the memory plan.
struct Program final {
    uint32_t ops_per_iteration = 0;
    uint32_t slots_per_op = 0;
};
constexpr Program kNoPlan{.ops_per_iteration = 8, .slots_per_op = 0};
constexpr Program kPacked{.ops_per_iteration = 1024, .slots_per_op = 8};

// The records of the run fill the log two times.  The pipeline keeps each region to the end of
// the run, so the log is half of a default one, and it holds four iterations of the larger program.
constexpr uint32_t kLogRecords = MetaLog::DEFAULT_CAPACITY / 2;
constexpr ::fixy::ByteCount kLogBudget{uint64_t{kLogRecords} * sizeof(TensorMeta)};
constexpr uint32_t kOpsPerLap = kLogRecords / kRecordsPerOp;
constexpr uint32_t kLaps = 2;
constexpr uint32_t kOps = kLaps * kOpsPerLap;

constexpr uint64_t kSchemaBase = 0xC000;
constexpr uint64_t kShapeBase = 0xD000;

// The number of an op in the run, from zero.
using OpNumber = ::fixy::Id<struct OpNumberTag, uint32_t>;

// The place of a record in its op: the inputs, and then the outputs.
using RecordPlace = ::fixy::Index<kRecordsPerOp>;
using OpRecords = ::fixy::FixedArray<TensorMeta, kRecordsPerOp>;

// An op holds its records, or it holds no tensor.
enum class OpTensors : uint8_t {
    held,
    none,
};

// The record at a place of an op.  Three lanes hold the number of the op and
// the place, so a record of another op or another place differs in each of
// them.  Such a record holds no data pointer, so the build gives it no slot.  A
// record with a slot has rows without a gap, so its slot stays small, and its
// address holds the op and the place too.
[[nodiscard]] TensorMeta record_of(Program const& program, OpNumber op, RecordPlace place) noexcept {
    const int64_t number = ::fixy::widen<int64_t>(op.raw());
    const int64_t at = ::fixy::narrow<int64_t>(place.raw()).expect("a place of a record fits in 64 signed bits");
    const bool has_slot = place.raw() >= kInputsPerOp && place.raw() < kInputsPerOp + program.slots_per_op;
    const ::fixy::FixedArray<crucible::TensorDim, 2> sizes{crucible::tensor_dim(has_slot ? number + 1 : number),
                                                           crucible::tensor_dim(at)};
    const ::fixy::FixedArray<crucible::TensorDim, 2> strides{
        crucible::tensor_dim(has_slot ? at : number * kRecordsPerOp + at + 1), crucible::tensor_dim(1)};
    TensorMeta meta{};
    if (has_slot) {
        meta.data_ptr = crucible::mint_synthetic_data_ptr(
            crucible::SyntheticAddress{(uint64_t{op.raw()} * kRecordsPerOp + place.raw() + 1) << 24});
    }
    meta.set_shape(
        crucible::mint_tensor_shape(crucible::TensorSizes{sizes.view()}, crucible::TensorStrides{strides.view()})
            .expect("a shape of rank 2"));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    return meta;
}

// The records of an op, in the order of their places.
[[nodiscard]] OpRecords records_of(Program const& program, OpNumber op) noexcept {
    OpRecords records{};
    for (const RecordPlace place : records.indices())
        records.set(place, record_of(program, op, place));
    return records;
}

// The entry of an op.  The place of the op in its iteration gives its schema
// and its shape, so each iteration repeats one signature.  The callsite hash
// holds the number of the op, one more than the number, and the detector
// reads no callsite hash.
[[nodiscard]] TraceRing::Entry entry_of(Program const& program, OpNumber op, OpTensors tensors) noexcept {
    const uint64_t position = op.raw() % program.ops_per_iteration;
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{kSchemaBase + position};
    entry.shape_hash = crucible::ShapeHash{kShapeBase + position};
    if (tensors == OpTensors::held) {
        entry.num_inputs = kInputsPerOp;
        entry.num_outputs = kOutputsPerOp;
    }
    return entry;
}

[[nodiscard]] crucible::CallsiteHash callsite_of(OpNumber op) noexcept {
    return crucible::CallsiteHash{uint64_t{op.raw()} + 1};
}

// The callback of each published region.  It runs on the thread of the
// publish stage, and the test reads its counts after the stop, which joins
// that thread.
struct CopyCheck {
    Program program{};
    // The producer raises it when an append meets a full log.  The callback
    // of the first region waits for it, and the publish stage releases no
    // record in that time.
    ::fixy::Atomic<bool> has_met_full{false};
    ::fixy::Atomic<bool> is_first_region{true};

    ::fixy::Atomic<uint64_t> regions{0u};
    // The regions with a memory plan.
    ::fixy::Atomic<uint64_t> planned{0u};
    ::fixy::Atomic<uint64_t> records{0u};
    ::fixy::Atomic<uint64_t> wrong_records{0u};
    ::fixy::Atomic<uint64_t> wrong_ops{0u};
    // One more than the number of the first op of the last checked region,
    // so zero means no region.
    ::fixy::Atomic<uint64_t> first_op_end{0u};

    void on_region_ready(crucible::MakeRegionCtx const&, BackgroundThread::PublishStage const&,
                         BackgroundThread::PublishedRegion const& ready) noexcept;
};

// The count of the records of the copy that differ from the records that the
// producer wrote for the op.
[[nodiscard]] uint64_t count_wrong_records(Program const& program, crucible::TraceEntry const& op,
                                           OpNumber number) noexcept {
    const OpRecords expected = records_of(program, number);
    uint64_t wrong = 0;
    uint32_t place = 0;
    const auto compare = [&expected, &wrong, &place](TensorMeta const& copied) noexcept {
        const RecordPlace at = RecordPlace::check(place).expect("an op holds at most kRecordsPerOp records");
        if (!(copied == expected.at(at))) ++wrong;
        ++place;
    };
    for (TensorMeta const& copied : op.input_metas())
        compare(copied);
    for (TensorMeta const& copied : op.output_metas())
        compare(copied);
    return wrong;
}

void CopyCheck::on_region_ready(crucible::MakeRegionCtx const&, BackgroundThread::PublishStage const&,
                                BackgroundThread::PublishedRegion const& ready) noexcept {
    if (is_first_region.load_acquire()) {
        is_first_region.store_release(false);
        while (!has_met_full.load_acquire()) {
            CRUCIBLE_SPIN_PAUSE;
        }
    }
    const crucible::DagRef<crucible::RegionNode const> region = ready.region;

    uint64_t wrong_op_count = region->num_ops() == program.ops_per_iteration ? 0u : 1u;
    uint64_t wrong_record_count = 0;
    const uint64_t first_number = region->op_at(0).callsite_hash.raw() - 1;
    for (uint32_t index = 0; index < region->num_ops(); ++index) {
        crucible::TraceEntry const& op = region->op_at(index);
        const OpNumber number{
            ::fixy::narrow<uint32_t>(op.callsite_hash.raw() - 1).expect("the number of an op fits in 32 bits")};
        const bool is_in_order = uint64_t{number.raw()} == first_number + index;
        const bool has_its_entry = op.schema_hash == entry_of(program, number, OpTensors::held).schema_hash
                                && op.num_inputs() == kInputsPerOp && op.num_outputs() == kOutputsPerOp;
        if (!is_in_order || !has_its_entry) {
            ++wrong_op_count;
            continue;
        }
        wrong_record_count += count_wrong_records(program, op, number);
    }
    // The publish stage publishes the regions in the order of their ops.
    if (first_number + 1 <= first_op_end.load_acquire()) ++wrong_op_count;
    first_op_end.store_release(first_number + 1);

    (void)regions.fetch_add_acq_rel(1u);
    if (region->plan.option().is_some()) (void)planned.fetch_add_acq_rel(1u);
    (void)records.fetch_add_acq_rel(uint64_t{region->num_ops()} * kRecordsPerOp);
    (void)wrong_records.fetch_add_acq_rel(wrong_record_count);
    (void)wrong_ops.fetch_add_acq_rel(wrong_op_count);
}

// Appends the entry of an op, and waits while the ring is full.
void append_op(crucible::test::TraceRig& rig, Program const& program, OpNumber op, OpTensors tensors,
               MetaIndex start) noexcept {
    const TraceRing::Entry entry = entry_of(program, op, tensors);
    while (!rig.has_room())
        CRUCIBLE_SPIN_PAUSE;
    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, start, crucible::ScopeHash{0}, callsite_of(op)));
}

// Records each op of the run.  The records of an op wait for room in the log,
// and each wait raises has_met_full.  Gives the count of the appends that met
// a full log.
[[nodiscard]] uint64_t record_run(crucible::test::TraceRig& rig, CopyCheck& check) noexcept {
    uint64_t full_waits = 0;
    for (uint32_t raw = 0; raw < kOps; ++raw) {
        // The ops from here on have one op more than the log holds.  The callback of the first
        // region now holds the publish stage, so nothing gives the log room, and an append
        // finds it full.
        if (raw == kOps - kOpsPerLap - 1) {
            while (check.is_first_region.load_acquire())
                CRUCIBLE_SPIN_PAUSE;
        }
        const OpNumber op{raw};
        const OpRecords records = records_of(check.program, op);
        MetaIndex start = rig.append_metas(records.view());
        while (!start.is_valid()) {
            check.has_met_full.store_release(true);
            ++full_waits;
            CRUCIBLE_SPIN_PAUSE;
            start = rig.append_metas(records.view());
        }
        append_op(rig, check.program, op, OpTensors::held, start);
    }
    // The first ops of the next iteration end the last iteration.  They hold
    // no tensor.
    for (uint32_t raw = kOps; raw < kOps + crucible::IterationDetector::K; ++raw)
        append_op(rig, check.program, OpNumber{raw}, OpTensors::none, MetaIndex::none());
    return full_waits;
}

// The regions of the store take at most the bytes that their rows state (BuiltRegion::most_arena_bytes),
// which bound the memory of the regions that wait for a publish.  A large region takes more than half of
// them, so the statement is not a loose one.
void check_region_bytes(Program const& program, BackgroundThread::PublishStageView const& view,
                        BackgroundThread::PublishStage const& stage) noexcept {
    const uint64_t regions = view.region_count(stage);
    const uint64_t rows = crucible::RegionRowLimit::rows_of(program.ops_per_iteration,
                                                            uint64_t{program.ops_per_iteration} * kRecordsPerOp);
    const uint64_t most = crucible::BuiltRegion::most_arena_bytes(
                              ::fixy::ElementCount{::fixy::strict_mul(regions, rows)}, ::fixy::ElementCount{regions})
                              .raw();
    const uint64_t bytes = view.region_bytes(stage).raw();
    CRUCIBLE_TEST_ASSERT(kTest, regions > 0 && bytes <= most);
    CRUCIBLE_TEST_ASSERT(kTest, program.slots_per_op == 0 || bytes > most / 2);
}

// Runs a program through the pipeline and compares the copies of its regions.
void run_program(Program const& program) {
    // The check and the CallRef of its callback come before the frame of the
    // thread, so the two outlive the join of the pipeline thread.
    CopyCheck check{.program = program};
    const BackgroundThread::RegionReadyCall on_ready =
        BackgroundThread::RegionReadyCall::bind<&CopyCheck::on_region_ready>(check);
    crucible::test::TraceRig rig{MetaIndex{0}, kLogBudget};
    const uint64_t full_waits = crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(),
        {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
        [&rig, &check](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
            const uint64_t waits = record_run(rig, check);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            auto after = std::move(running).stop();
            after.run_on_publish_stage([&check](BackgroundThread::PublishStageView& view,
                                                BackgroundThread::PublishStage const& stage) noexcept {
                check_region_bytes(check.program, view, stage);
            });
            return waits;
        });

    CRUCIBLE_TEST_ASSERT(kTest, full_waits > 0 && "the producer never met a full log");
    CRUCIBLE_TEST_ASSERT(kTest, rig.log_total_produced() == MetaIndex{uint64_t{kLaps} * kLogRecords});
    CRUCIBLE_TEST_ASSERT(kTest, rig.log_total_released() == rig.log_total_produced()
                                    && "the floor of the last commit marker did not release each record");
    CRUCIBLE_TEST_ASSERT(kTest, check.wrong_ops.load_acquire() == 0
                                    && "a region held an op out of order, or an op that the producer did not record");
    CRUCIBLE_TEST_ASSERT(kTest, check.wrong_records.load_acquire() == 0
                                    && "a copy of the build held a record that the producer did not write for its op");
    CRUCIBLE_TEST_ASSERT(kTest, check.regions.load_acquire() >= kOps / program.ops_per_iteration / 2
                                    && "the pipeline published too few regions to check the copies");
    CRUCIBLE_TEST_ASSERT(kTest,
                         check.planned.load_acquire() == (program.slots_per_op == 0 ? 0 : check.regions.load_acquire())
                             && "a region of a program with slots has a plan");
    CRUCIBLE_TEST_ASSERT(kTest, check.first_op_end.load_acquire() > kOpsPerLap
                                    && "no checked region held the records of the second lap");

    ::fixy::check::pass(kTest,
                        "test_background_thread_copy_before_release: PASSED (ops of an iteration={}, regions={}, "
                        "records={}, full waits={})\n",
                        program.ops_per_iteration, check.regions.load_acquire(), check.records.load_acquire(),
                        full_waits);
}

// The records of one append of the next test.
constexpr uint32_t kBatch = 64;
using Batch = ::fixy::FixedArray<TensorMeta, kBatch>;

// The pointer of the record at a position of the log, which no other position has.
[[nodiscard]] auto pointer_at(uint64_t position) noexcept {
    return crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{(position + 1) << 16});
}

[[nodiscard]] Batch batch_at(uint64_t first) noexcept {
    Batch batch{};
    for (const auto index : batch.indices())
        batch.set(index, crucible::test::synthetic_meta(crucible::SyntheticAddress{(first + index.raw() + 1) << 16}));
    return batch;
}

// Appends the batches from next up to end, and moves next there.
void append_to(crucible::test::OpenLog& log, uint64_t& next, uint64_t end) noexcept {
    for (; next < end; next += kBatch) {
        const Batch batch = batch_at(next);
        CRUCIBLE_TEST_ASSERT(kTest, log.try_append(crucible::mint_meta_run(batch.view())) == MetaIndex{next});
    }
}

// The copy of a long run tells each position that it is through with, and the test gives the records
// before that position back at once.  The log is full before the copy, so each append of the next lap
// goes into a segment that the copy told.  A copy that read such a record again would hold a record of
// the next lap.
void release_each_part_of_a_copy() {
    constexpr uint64_t kSegment = MetaLog::SEGMENT_RECORDS;
    constexpr uint64_t kPart = MetaLog::COPY_SEGMENTS * kSegment;
    constexpr uint64_t kFirst = kSegment / 2;
    constexpr uint64_t kEnd = 2 * kPart + kSegment / 2;
    constexpr uint32_t kCount = kEnd - kFirst;
    crucible::test::OpenLog log{MetaIndex{0}, kLogBudget};
    uint64_t next = 0;
    append_to(log, next, log.capacity());
    const Batch past_the_room = batch_at(next);
    CRUCIBLE_TEST_ASSERT(kTest, !log.try_append(crucible::mint_meta_run(past_the_room.view())).is_valid());

    uint64_t parts = 0;
    const auto give_back = [&log, &next, &parts](MetaIndex copied) noexcept {
        ++parts;
        CRUCIBLE_TEST_ASSERT(kTest, copied.raw() == ::fixy::min(kEnd, parts * kPart));
        log.release_to(copied);
        append_to(log, next, log.capacity() + copied.raw());
    };
    ::fixy::with_bump_arena(
        kTest.cap().alloc,
        ::fixy::ArenaBlockSize{::fixy::Quantity<::fixy::unit::Byte, size_t>{(kCount + 1) * sizeof(TensorMeta)}},
        [&log, &give_back](auto& arena) noexcept {
            const auto written = log.copy_run_written(arena, MetaIndex{kFirst}, kCount, give_back);
            uint64_t position = kFirst;
            for (const TensorMeta& record : written.view()) {
                CRUCIBLE_TEST_ASSERT(kTest, record.data_ptr == pointer_at(position)
                                                && "the copy holds a record of the next lap");
                ++position;
            }
            CRUCIBLE_TEST_ASSERT(kTest, position == kEnd);
        });
    CRUCIBLE_TEST_ASSERT(kTest, parts == 3);
}

}  // namespace

int main() {
    release_each_part_of_a_copy();
    run_program(kNoPlan);
    run_program(kPacked);
    return 0;
}
