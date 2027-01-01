// The recording and shadow-dispatch leaves, measured so the number means
// something, plus a gate that fails when it moves.
//
// Why this file exists next to bench_dispatch.cpp
// ------------------------------------------------
// One unchanging op that a Vigil records again and again is an iteration to
// the detector. The detector builds a region, and the Vigil is in COMPILED
// mode after about 128 calls. A record case that dispatches such an op times
// the compiled leaf after that. The cases here hold RECORD mode with a
// schema hash that never repeats, and abort if the mode changes under them.
// The record cases of bench_dispatch do the same, and this file adds the gate.
//
// The COMPILED leaf has no such problem: that path never touches the ring at
// all. One compiled case is repeated here so the gate covers both leaves from
// a single binary.
//
// The first lap of the metadata log
// ---------------------------------
// The first lap of the log writes segments that no record wrote before, and a
// later lap writes over old records.  A program is in a later lap after some
// iterations, so two cases record a whole lap before they measure.  One of
// them has the op of the other cases.  The other one has an op with eight
// sizes, such as a view of rank 8.  Its scalars do not fit the slots of an
// entry, so the recorder also writes a tail (crucible/ScalarTail.h).
//
// The five other cases, and which of them to believe
// --------------------------------------------------
// "record leaf [2 appends, no drainer]" is the producer-side cost of one
// record: the MetaLog append and the ring append that record_op makes, with
// no background thread reading behind them. This is the number the
// foreground-recording claim is about.
//
// The two Vigil cases keep the real drainer. They are the faithful shape and
// they are also the unusable ones: a consumer doing graph building cannot
// keep up with a producer that has no work at all between ops, so the
// consumer's stalls arrive through the shared counters as tail samples two
// to four orders of magnitude above the median. Measured, their
// coefficient of variation runs from 200% to 4,400%. Production puts
// microseconds of model compute between two ops and the drainer keeps up; a
// tight loop is the one shape the design never has to survive. They are kept
// because the contrast is the evidence, not because their numbers are
// quotable, and the baseline marks them advisory so they report without ever
// failing the build.
//
// "burst of 57000 ops" is the price of the first records of a program that
// records with no pause: the mean of one op, with the page faults of the
// metadata log.  The baseline marks it advisory.
//
// A batch of eight on the other Vigil cases, because the timer costs about 26
// cycles and the body is shorter than that at batch one. Each recorded
// sample is then a mean of eight, which attenuates the tail: p99.9 and max
// on them are floors, not estimates.

#include "bench_harness.h"
#include "../test/trace_rig.h"

#include <foundation/effects/Effect.h>
#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <fixy/os/Sched.h>

#include <cstdint>

using namespace crucible;

namespace {

// The most records of each kind of an op of this file: one input and one
// output.
constexpr uint32_t kRecordCeiling = 1;

// Certifies an Entry this file built field by field, so it can reach
// record_op and dispatch_op, which take the second trust tag.  The leaves
// are those of the record of a native kernel, so the entry takes the door of
// that path: the ceiling door of the trust ladder, which proves at compile
// time that the ladder admits each entry with at most kRecordCeiling records
// of each kind, and tests the schema hash.
//
// The two helpers of an op are inline in each timed body.  A body with a
// call to a helper times the call too, and the choice of the inliner changes
// from one build of this file to the next.
[[nodiscard]] CRUCIBLE_INLINE TraceRing::ValidatedEntry certify_synthetic_entry(TraceRing::SealedEntry const& entry
                                                                                CRUCIBLE_LIFETIMEBOUND) noexcept {
    return validate_entry_within_ceiling<kRecordCeiling>(mint_ffi_entry(entry));
}
TraceRing::ValidatedEntry certify_synthetic_entry(TraceRing::SealedEntry const&&) =
    delete("the tag names the sealed entry, and a temporary sealed entry ends before the tag");

// Certifies an entry this file sealed, and pairs it with its sealed records,
// so it can reach record_op and dispatch_op.  The process ends when the count
// of the records disagrees with the entry.  The op holds a Ref of the sealed
// entry and a View of the sealed list.
template <std::size_t N>
[[nodiscard]] CRUCIBLE_INLINE ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const& entry
                                                               CRUCIBLE_LIFETIMEBOUND,
                                                               SealedRecords<N> const& records
                                                               CRUCIBLE_LIFETIMEBOUND) noexcept {
    return crucible::mint_validated_op(certify_synthetic_entry(entry), records)
        .expect("the count of the records agrees with the entry");
}
template <std::size_t N>
ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const&&, SealedRecords<N> const&) =
    delete("the op keeps a Ref of the sealed entry, and a temporary sealed entry ends before the op");
template <std::size_t N>
ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const&, SealedRecords<N> const&&) =
    delete("the op keeps a View of the sealed list, and a temporary list ends before the op");

// ── Shape of the traced op ─────────────────────────────────────────

constexpr uint32_t NUM_OPS = 8;
constexpr uint32_t K = Vigil::ALIGNMENT_K;

constexpr ::fixy::FixedArray<SchemaHash, NUM_OPS> SCHEMA{
    SchemaHash{0x100}, SchemaHash{0x101}, SchemaHash{0x102}, SchemaHash{0x103},
    SchemaHash{0x104}, SchemaHash{0x105}, SchemaHash{0x106}, SchemaHash{0x107},
};
constexpr ::fixy::FixedArray<ShapeHash, NUM_OPS> SHAPE{
    ShapeHash{0x200}, ShapeHash{0x201}, ShapeHash{0x202}, ShapeHash{0x203},
    ShapeHash{0x204}, ShapeHash{0x205}, ShapeHash{0x206}, ShapeHash{0x207},
};

// The sealed entry of op 1 of the cycle (one input and one output) with the
// schema hash of one body.  A timed body of a RECORD row seals an entry with
// a new hash for each op, so the stream has no period.  The build writes each
// field in the storage of the seal, as the product path does, and copies no
// entry.
[[nodiscard]] CRUCIBLE_INLINE TraceRing::SealedEntry seal_body_entry(SchemaHash schema_hash) noexcept {
    return TraceRing::SealedEntry{::fixy::build_sealed, [schema_hash]() noexcept {
                                      TraceRing::Entry built{};
                                      built.schema_hash = schema_hash;
                                      built.shape_hash = SHAPE.at(::fixy::index<1>());
                                      built.num_inputs = 1;
                                      built.num_outputs = 1;
                                      return built;
                                  }};
}

// The sizes of the op with a tail, which are whole numbers.  The first four
// stand in the slots of the entry, and the last slot holds a digest.
constexpr uint8_t kSizes = 8;

// The entry of seal_body_entry with the scalar slots of an op of kSizes sizes.
// The digest is a constant, because the recorder only copies it.
[[nodiscard]] CRUCIBLE_INLINE TraceRing::SealedEntry seal_sizes_entry(SchemaHash schema_hash) noexcept {
    return TraceRing::SealedEntry{::fixy::build_sealed, [schema_hash]() noexcept {
                                      TraceRing::Entry built{};
                                      built.schema_hash = schema_hash;
                                      built.shape_hash = SHAPE.at(::fixy::index<1>());
                                      built.num_inputs = 1;
                                      built.num_outputs = 1;
                                      built.num_scalar_args = kScalarSlots;
                                      built.scalar_values = {2, 3, 4, 5, 0x5E1F};
                                      return built;
                                  }};
}

// The tail of the op of seal_sizes_entry: each size from the slot of the digest on.
[[nodiscard]] ScalarTail tail_of_sizes() noexcept {
    ScalarTail tail{};
    for (uint8_t position = kScalarSlots - 1; position < kSizes; ++position)
        CRUCIBLE_BENCH_CHECK(tail.try_append(int64_t{position} + 2, position, ScalarType2::INT));
    return tail;
}

// The position of an op in the cycle of the NUM_OPS ops.
using OpSlot = ::fixy::Index<NUM_OPS>;

// The position after slot in the cycle of the ops.  A remainder is below its
// divisor, so the optimizer removes the check of the index.
[[nodiscard]] OpSlot next_in_cycle(OpSlot slot) noexcept {
    return OpSlot::check((slot.raw() + 1) % NUM_OPS).expect("a remainder is below its divisor");
}

// The ring bounds the run. Warmup plus samples must stay below it so that
// every timed body appends rather than being refused.
constexpr uint32_t RING_CAPACITY = TraceRing::CAPACITY;
constexpr size_t RECORD_WARMUP = 1000;
constexpr size_t RECORD_SAMPLES = 7000;
// Eight appends inside one timed region. At batch 1 the timer costs about
// 26 cycles, which is more than the append being timed, and subtracting a
// mean overhead from each sample leaves a variance far larger than the
// signal. Eight puts roughly 120 ns under the bracket against a ~10 ns
// overhead. The price is that each recorded sample is a mean of eight, so
// the tail figures are attenuated: a single slow append is averaged with
// seven fast ones. p99.9 and max below are floors on the real tail, not
// estimates of it.
constexpr size_t RECORD_BATCH = 8;
constexpr size_t RECORD_BODIES = RECORD_WARMUP + RECORD_SAMPLES * RECORD_BATCH;
static_assert(RECORD_BODIES < RING_CAPACITY,
              "A recording case must finish before the ring fills, or it measures the reject path "
              "instead of an append. Lower RECORD_SAMPLES or drain between samples.");

// The cores of the threads of a Vigil row (the cores of a run of
// bench/bench_harness.h).  A Vigil runs five background threads: the thread
// of its pipeline and the four stages of the pipeline, which drain, detect,
// build and publish.  The bench states six threads with CORES 6 in
// bench/CMakeLists.txt, so loop bench gives it six isolated cores of one L3
// group.  The measuring thread, the producer, takes the core of slot 0.  Each
// Vigil starts in run_on_cores() with the cores of the slots 1 to 5 as the
// mask of its pipeline thread, and the pipeline pins each stage to its own
// core of that mask (fixy/concurrent/StageCpus.h).  The pipeline thread waits
// in the join of the stages, so it can share a core with a stage.  A stage
// that shares the core of the producer turns the producer into a thread that
// waits on the consumer, and that shows as outliers of milliseconds.
//
// The producer pins itself before it allocates the rings of a row, so the
// pages of the rings come from the NUMA node of its core.  A row with the
// buffers on another node measures the interconnect: 22.4 ns against 11.1 ns
// for the same binary.  The cores of a claim share one node.
//
// A run with no isolated core in its affinity, such as the run of ctest, has
// no core for a slot: the harness picks the core of the producer, and the
// threads of the Vigil keep the affinity of the process.
struct RowCores {
    ::fixy::Option<::fixy::CpuIndex> record{};
    ::fixy::AffinityMask vigil{};
};

// The background threads of a Vigil: the pipeline thread and its four stages.
constexpr std::size_t kVigilThreads = 5;

[[nodiscard]] RowCores row_cores() noexcept {
    const bench::Cores cores = bench::Cores::of_calling_thread();
    return RowCores{.record = cores.of_slot(bench::kMeasuringSlot), .vigil = cores.from_slot(bench::ThreadSlot{1})};
}

// A Vigil whose background threads run on the cores of the slots 1 to 5.
[[nodiscard]] Vigil make_vigil(RowCores const& cores) {
    return bench::run_on_cores(cores.vigil, [] {
        return mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, Vigil::Config{});
    });
}

// The core of the producer: the core of slot 0, or the core of
// CRUCIBLE_BENCH_CORE, or no value for the pick of the harness.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> record_core_of(RowCores const& cores) noexcept {
    return cores.record.is_some() ? cores.record : bench::env_core();
}

// The iteration and the position of an op: the two parts of its synthetic
// data address.
enum class IterationNumber : std::uint32_t {
};
enum class OpPosition : std::uint32_t {
};

// The synthetic data address of the op at a position of an iteration.  No
// tensor lives there, and the bench reads only the bits of the address.
[[nodiscard]] SyntheticAddress fake_address(IterationNumber iter, OpPosition op) noexcept {
    const std::uint32_t low =
        (static_cast<std::uint32_t>(iter) + 1) * 0x100000 + (static_cast<std::uint32_t>(op) + 1) * 0x1000;
    return SyntheticAddress{low};
}

TensorMeta make_meta(SyntheticAddress address) noexcept {
    TensorMeta m{};
    m.set_shape(vector_tensor_shape(tensor_dim(1024)));
    m.dtype = ScalarType::Float;
    m.device_type = DeviceType::CPU;
    m.device_idx = 0;
    m.layout = Layout::Strided;
    m.data_ptr = mint_synthetic_data_ptr(address);
    return m;
}

// The entry of an op and its records, each sealed when the op is made
// (TraceRing::SealedEntry, and SealedRecords of crucible/ValidatedOp.h).  A
// COMPILED body mints the op from the sealed entry and records, so it copies
// no byte.  A RECORD body seals a new entry for each op (seal_body_entry),
// as the product path does.  The product path of the vessel mints the op
// from the one writer of the run of a frame, and these bodies mint it from a
// sealed list, so they are not the product path.  An op does not move, so
// the ops of a cycle live in a heap array, and a body of the cycle reads the
// ops through a View of a fixed extent, which it holds by value.
struct OpData {
    TraceRing::SealedEntry entry;
    SealedRecords<2> records;
};

OpData make_op(uint32_t iter, uint32_t op_idx) noexcept {
    const OpSlot slot = OpSlot::check(op_idx).expect("the position of an op is below NUM_OPS");
    ::fixy::FixedList<TensorMeta, 2> records{};
    if (op_idx > 0)
        (void)records.append(make_meta(fake_address(IterationNumber{iter}, OpPosition{op_idx - 1})))
            .expect("the list holds the two records of an op");
    (void)records.append(make_meta(fake_address(IterationNumber{iter}, OpPosition{op_idx})))
        .expect("the list holds the two records of an op");
    return OpData{.entry = TraceRing::SealedEntry{::fixy::build_sealed,
                                                  [&slot, op_idx]() noexcept {
                                                      TraceRing::Entry built{};
                                                      built.schema_hash = SCHEMA.at(slot);
                                                      built.shape_hash = SHAPE.at(slot);
                                                      built.num_inputs = (op_idx == 0) ? 0 : 1;
                                                      built.num_outputs = 1;
                                                      return built;
                                                  }},
                  .records = SealedRecords<2>{std::move(records)}};
}

// The report of a row on a ring and a log of its own, as a Vigil holds them.
// The two live on the heap.  The row runs in the frames of the two Boxes,
// with a Ref of the ring and a Ref of the log.  The frame of the ring makes
// the Box of the log, so no body captures a Box.  A report owns its samples,
// so it is no result of a frame: the inner body moves it into report.
template <class Row>
[[nodiscard]] bench::Report report_on_ring_and_log(::foundation::effects::Alloc alloc, Row const& row) {
    ::fixy::Box<crucible::test::OpenRing> ring_box = ::fixy::mint_box<crucible::test::OpenRing>(alloc);
    bench::Report report{};
    auto const on_ring = [&row, &report, alloc](crucible::test::OpenRing& ring) noexcept {
        ::fixy::Box<crucible::test::OpenLog> log_box = ::fixy::mint_box<crucible::test::OpenLog>(alloc);
        log_box = ::fixy::with_mut(std::move(log_box), [&row, &report, &ring](crucible::test::OpenLog& log) noexcept {
            report = row(::fixy::to(ring), ::fixy::to(log));
        });
    };
    ring_box = ::fixy::with_mut(std::move(ring_box), on_ring);
    return report;
}

void feed_record(Vigil& vigil, uint32_t iter) {
    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(iter, i);
        (void)vigil.record_op(certify_synthetic_op(d.entry, d.records));
    }
}

void feed_trigger(Vigil& vigil, uint32_t iter) {
    for (uint32_t i = 0; i < IterationDetector::K; i++) {
        auto d = make_op(iter, i);
        (void)vigil.record_op(certify_synthetic_op(d.entry, d.records));
    }
}

void wait_region_published(Vigil& vigil) {
    uint64_t spins = 0;
    while (!vigil.has_pending_region()) {
        if (++spins > 100000000) ::fixy::fatal("bench_record_leaf: Vigil never published a region");
        CRUCIBLE_SPIN_PAUSE;
    }
}

void align_and_activate(Vigil& vigil, uint32_t iter) {
    for (uint32_t i = 0; i < K; i++) {
        auto d = make_op(iter, i);
        [[maybe_unused]] auto r = vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
    }
    for (uint32_t i = K; i < NUM_OPS; i++) {
        auto d = make_op(iter, i);
        [[maybe_unused]] auto r = vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
    }
}

void setup_compiled_vigil(Vigil& vigil) {
    feed_record(vigil, 0);
    feed_record(vigil, 1);
    feed_trigger(vigil, 2);
    const ::fixy::TestRunnerCtx waiter{::foundation::effects::testing::test()};
    vigil.flush(waiter).expect("the pipeline of the bench runs");
    wait_region_published(vigil);
    align_and_activate(vigil, 3);
}

// Records one op and waits until the background processed it, so the stage
// threads of the pipeline run on their cores before a row measures.  A stage
// thread starts on the core of the pipeline thread and moves to its own core
// when it runs, so a start inside the sampled loop waits behind the other
// threads of that core.  The pause check saw such a start: a stage waited
// 1.6 ms in 5 arrivals.  The schema hash of the op is not one of the hashes of
// the rows.
void start_pipeline(Vigil& vigil) {
    const OpData d = make_op(0, 1);
    const TraceRing::SealedEntry entry = seal_body_entry(SchemaHash{0x900});
    static_cast<void>(vigil.record_op(certify_synthetic_op(entry, d.records)));
    const ::fixy::TestRunnerCtx waiter{::foundation::effects::testing::test()};
    vigil.flush(waiter).expect("the pipeline of the bench runs");
}

// The report of dispatch_op on the RECORD path in a later lap of each ring.  seal gives the entry of
// an op from its schema hash.  give_tail puts the tail of the op into the record stack of the Vigil
// just before the dispatch, as a recording path does, or it does nothing.
//
// The ops of the first lap are those of the row, and each one has two records.  A lap of the
// metadata log is 524,288 of them.  That is 8 laps of the trace ring, and of the tail ring for an op
// with a tail.  The lap waits for the pipeline after each half of the trace ring, so each ring takes
// each op, and the last wait leaves the rings empty for the row.
template <class Seal, class GiveTail>
[[nodiscard]] CRUCIBLE_NOINLINE bench::Report report_later_lap(RowCores const& cores, ::fixy::TextView name,
                                                               Seal const& seal, GiveTail const& give_tail) {
    constexpr uint64_t kOpsOfLap = MetaLog::DEFAULT_CAPACITY / 2;
    constexpr uint64_t kOpsOfPart = RING_CAPACITY / 2;
    static_assert(kOpsOfLap % kOpsOfPart == 0 && MetaLog::TAIL_CAPACITY <= kOpsOfLap);
    Vigil vigil = make_vigil(cores);
    start_pipeline(vigil);
    const OpData d = make_op(0, 1);
    uint64_t tick = 0;
    uint64_t recorded = 0;
    const auto record_one = [&] {
        const TraceRing::SealedEntry entry = seal(SchemaHash{0x1000000u + tick++});
        give_tail(vigil);
        const auto r = vigil.dispatch_op(certify_synthetic_op(entry, d.records));
        recorded += static_cast<uint64_t>(r.is_record());
        bench::do_not_optimize(r);
    };
    const ::fixy::TestRunnerCtx waiter{::foundation::effects::testing::test()};
    for (uint64_t op = 1; op <= kOpsOfLap; ++op) {
        record_one();
        if (op % kOpsOfPart == 0) vigil.flush(waiter).expect("the pipeline of the bench runs");
    }
    bench::Report report = bench::Run(name)
                               .warmup(RECORD_WARMUP)
                               .samples(RECORD_SAMPLES)
                               .batch(RECORD_BATCH)
                               .core(record_core_of(cores))
                               .measure(record_one);
    vigil.flush(waiter).expect("the pipeline of the bench runs");
    const auto log = vigil.meta_log_figures();
    if (recorded != tick || log.refused_ops != 0 || log.refused_tails != 0)
        ::fixy::fatal("bench_record_leaf: {} of {} calls took the RECORD path in {}, and the log refused {} ops and {} "
                      "tails",
                      recorded, tick, name, log.refused_ops, log.refused_tails);
    bench::print_thread_cpus(name);
    return report;
}

// ── A burst with no pause ──────────────────────────────────────────
//
// The first records of a program go into segments of the metadata log that no
// record used.  The publish stage gives some of them their pages ahead of the
// producer.  A producer with no pause passes these, and then it takes one page
// fault for each 23 records (crucible/LogRows.h).  So each run has a new
// Vigil.  The ring has room for the whole burst, so it refuses no op.
constexpr uint32_t BURST_OPS = 57000;
constexpr uint32_t BURST_RECORDS = 4;
constexpr std::size_t BURST_RUNS = 9;
static_assert(BURST_OPS < RING_CAPACITY, "a burst fits the ring, or it measures the reject path");

// The mean time of one op of one burst, in ns.
[[nodiscard]] double burst_op_ns(RowCores const& cores, SealedRecords<BURST_RECORDS> const& records) {
    Vigil vigil = make_vigil(cores);
    start_pipeline(vigil);
    const uint64_t start = bench::rdtsc_start();
    for (uint32_t op = 0; op < BURST_OPS; ++op) {
        const TraceRing::SealedEntry entry{::fixy::build_sealed, [op]() noexcept {
                                               TraceRing::Entry built{};
                                               built.schema_hash = SchemaHash{0x1000000u + op};
                                               built.shape_hash = SHAPE.at(::fixy::index<1>());
                                               built.num_inputs = BURST_RECORDS - 1;
                                               built.num_outputs = 1;
                                               return built;
                                           }};
        const ValidatedOp validated =
            crucible::mint_validated_op(validate_entry_within_ceiling<BURST_RECORDS>(mint_ffi_entry(entry)), records)
                .expect("the count of the records agrees with the entry");
        if (!vigil.record_op(validated)) ::fixy::fatal("the ring refused an op of a burst that fits it");
    }
    const uint64_t end = bench::rdtsc_end();
    return static_cast<double>(end - start) * bench::Timer::ns_per_cycle() / BURST_OPS;
}

[[nodiscard]] bench::Report report_burst(RowCores const& cores) {
    ::fixy::FixedList<TensorMeta, BURST_RECORDS> list{};
    for (uint32_t record = 0; record < BURST_RECORDS; ++record)
        (void)list.append(make_meta(fake_address(IterationNumber{0}, OpPosition{record})))
            .expect("the list holds the records of one op");
    const SealedRecords<BURST_RECORDS> records{std::move(list)};
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<double>::constant<BURST_RUNS>(),
        [&cores, &records](std::size_t) noexcept { return burst_op_ns(cores, records); });
    return bench::report_of_samples(bench::name_of("burst of 57000 ops [4 metas, new Vigil]"),
                                    ::fixy::ElementCount{BURST_OPS}, samples);
}

// ── The gate ───────────────────────────────────────────────────────
//
// A ceiling per case, in nanoseconds, read from a committed file, plus a
// flag saying whether that case is allowed to fail the build. The numbers
// were measured on one machine, so a case only gates where the run still
// looks like the one that produced them.

struct Ceiling {
    bench::RunName name{};
    double p50_ns = 0.0;
    double p99_ns = 0.0;
    bool gate = false;  // false = report the case, never fail on it
};

// The rows of a baseline file, at most, and its bytes, at most.
constexpr std::size_t kCeilings = 16;
constexpr std::size_t kBaselineBytes = 8192;

// Whether the baseline file opened, so that a missing file and a file with
// no row differ.
enum class BaselineFile : std::uint8_t {
    Missing,
    Present,
};

// The rows of a baseline file, in the order of the file.
struct Baseline {
    BaselineFile file = BaselineFile::Missing;
    ::fixy::FixedList<Ceiling, kCeilings> rows{};
};

// Sized from the observed run-to-run spread of p50 across ten interleaved
// runs on a loaded box: 0.0% for the compiled leaf, 11% for the recording
// leaf. A tighter bound turns a busy machine red, which trains people to
// ignore it.
constexpr double kTolerance = 1.30;

// The gate compares p50 and nothing else, and the reason is measured rather
// than assumed. Over ten interleaved runs the compiled leaf held p50 to a
// 0.0% spread while its p99 ranged 4.64 to 8.12 ns, a factor of 1.75. A
// ceiling wide enough not to redden on that p99 would be too wide to catch
// any regression worth catching. p99 is printed on every line and recorded
// in the baseline so a person can see it move; it just does not vote.
constexpr bool kGateOnP99 = false;

// Within-run cv is not the criterion, though it is the obvious one to reach
// for. Measured across ten runs of each case: the recording leaf held its
// p50 to a 0.0% run-to-run spread while its within-run cv read 483%. A
// bimodal operation — an append that crosses a cache line against one that
// does not — has a large sample spread and a perfectly reproducible median.
// Skipping on cv would skip exactly the case that reproduces best.
//
// drift_flag is the criterion instead. The harness computes it by comparing
// the first half of the samples against the second, which is what catches a
// machine that changed under the run: a frequency step, another tenant
// arriving, a cache going cold. It needs 200 samples to compute, so before
// the wall-cap unit fix in bench_harness.h — which left every run with 64 —
// it could never fire at all.

// The text after the first count characters of a text.
[[nodiscard]] ::fixy::TextView text_after(::fixy::TextView text, std::size_t count) noexcept {
    return crucible::warden::detail::text_suffix(text, count);
}

// The value of a decimal number of a baseline: digits, a point and digits,
// after the blanks that lead it, up to the first other character.  The
// number holds at most 15 digits and at most 15 after the point, so the
// integer of its digits and the power of ten are exact doubles, and their
// quotient is the nearest double to the decimal value, as strtod gives it.
// Each other form ends the process, because the bench reads its own
// committed file.  Complexity: linear in the digits.
[[nodiscard]] double decimal_value(::fixy::TextView text) noexcept {
    constexpr std::size_t kMostDigits = 15;
    std::uint64_t digits = 0;
    std::size_t count = 0;
    std::size_t after_point = 0;
    bool is_after_point = false;
    for (char const character : crucible::warden::detail::trim_blanks(text)) {
        if (character == '.' && !is_after_point) {
            is_after_point = true;
            continue;
        }
        if (character < '0' || character > '9') break;
        digits = digits * 10 + static_cast<std::uint64_t>(character - '0');
        ++count;
        after_point += is_after_point ? std::size_t{1} : std::size_t{0};
    }
    if (count == 0 || count > kMostDigits) {
        ::fixy::fatal("a number of the baseline is no decimal of 1 to {} digits: '{}'", kMostDigits, text);
    }
    double scale = 1.0;
    for (std::size_t place = 0; place < after_point; ++place)
        scale *= 10.0;
    return static_cast<double>(digits) / scale;
}

// A deliberately small reader: the file is a flat list of
// {"name":..,"p50_ns":..,"p99_ns":..} objects and nothing else, so a full
// JSON parser would be a dependency bought for no reason.  The file of the
// baseline tells if the file opens, so that a missing file and a file with
// no row differ.  A key is searched from the end of the name of its row
// onward.  Complexity: linear in the bytes of the file for each row.
[[nodiscard]] Baseline read_baseline(::foundation::os::AbsoluteCText path) noexcept {
    Baseline baseline{};
    ::fixy::FixedText<kBaselineBytes> file{};
    if (::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, path, file)
            .is_err())
        return baseline;
    baseline.file = BaselineFile::Present;
    if (file.size() == kBaselineBytes) {
        ::fixy::fatal("the baseline {} holds {} bytes or more, and the reader holds fewer", path.view(),
                      kBaselineBytes);
    }
    const ::fixy::TextView text = file.view();
    // The value of a key starts after "key":.  None when the key is absent.
    const auto value_after = [&text](::fixy::TextView needle,
                                     std::size_t from) noexcept -> ::fixy::Option<::fixy::TextView> {
        const ::fixy::TextView rest = text_after(text, from);
        ::fixy::Option<std::size_t> found = ::fixy::find(rest, needle);
        if (found.is_none()) return ::fixy::none;
        return ::fixy::some(text_after(rest, std::move(found).value_or(0) + needle.size()));
    };
    constexpr ::fixy::TextView kName{"\"name\":"};
    std::size_t pos = 0;
    for (;;) {
        ::fixy::Option<std::size_t> name_at = ::fixy::find(text_after(text, pos), kName);
        if (name_at.is_none()) break;
        const std::size_t key = pos + std::move(name_at).value_or(0);
        ::fixy::Option<std::size_t> open = ::fixy::find(text_after(text, key + kName.size()), '"');
        if (open.is_none()) break;
        const std::size_t q1 = key + kName.size() + std::move(open).value_or(0);
        ::fixy::Option<std::size_t> close = ::fixy::find(text_after(text, q1 + 1), '"');
        if (close.is_none()) break;
        const std::size_t q2 = q1 + 1 + std::move(close).value_or(0);
        ::fixy::Option<::fixy::TextView> p50 = value_after("\"p50_ns\":", q2);
        ::fixy::Option<::fixy::TextView> p99 = value_after("\"p99_ns\":", q2);
        if (p50.is_none() || p99.is_none()) break;
        Ceiling row{};
        row.name = bench::name_of(crucible::warden::detail::text_prefix(text_after(text, q1 + 1), q2 - q1 - 1));
        row.p50_ns = decimal_value(std::move(p50).value_or(::fixy::TextView{}));
        row.p99_ns = decimal_value(std::move(p99).value_or(::fixy::TextView{}));
        // The gate field is the integer 0 or 1.
        row.gate = value_after("\"gate\":", q2)
                       .match(
                           [](::fixy::TextView value) noexcept {
                               return bench::detail::leading_number(value).value_or(0) != 0;
                           },
                           []() noexcept { return false; });
        if (baseline.rows.append(row).is_err()) {
            ::fixy::fatal("the baseline {} holds more than {} rows", path.view(), kCeilings);
        }
        pos = q2 + 1;
    }
    return baseline;
}

}  // namespace

int main() {
    // Before anything allocates and before the first Vigil starts its drain
    // thread.  With no isolated core, each case falls back to the pin of the
    // harness, and the numbers are noisier.
    const RowCores cores = row_cores();
    bench::print_system_info();
    for (::fixy::CpuIndex const record : cores.record) {
        bench::pin_calling_thread_to(record).expect("the pin of the producer to the core of slot 0");
    }
    if (cores.record.is_none()) {
        bench::print(
            "  NOTE: no isolated core in the affinity: the harness picks the core, and the numbers are noisy.\n");
    } else if (cores.vigil.popcount() < kVigilThreads) {
        bench::print("  NOTE: {} isolated cores for the {} background threads of each Vigil, so some of them share "
                     "a core.  Run the bench through loop bench, which claims its six cores.\n",
                     cores.vigil.popcount(), kVigilThreads);
    } else {
        bench::print("  producer on cpu{}, the background threads of each Vigil on {} cores\n",
                     bench::printed_cpu(cores.record), cores.vigil.popcount());
    }
    bench::elevate_priority();

    // The six recording cases below, and the compiled one.
    ::fixy::FixedList<bench::Report, 7> reports{};

    // ── The recording leaf with no drainer behind it ────────────────
    //
    // This is the number the "foreground records at N ns/op" claim is
    // about, and it is the only recording case here that holds still.
    //
    // record_op is two calls and nothing else: MetaLog::try_append then
    // TraceRing::try_append. Both are reproduced against standalone rings
    // so that no background thread is reading the lines being written. The
    // Vigil-based cases further down keep the drainer, and pay for it: a
    // consumer doing graph building cannot keep up with a producer that has
    // no work between ops, so its stalls arrive through the shared counters
    // as microsecond outliers. Production puts microseconds of model
    // compute between two ops and the drainer keeps up; a tight loop is the
    // one shape the design does not have to survive.
    //
    // Reset on full rather than a bounded run, so the sample count is free.
    // The ring takes 65,536 entries and the log 1,048,576, so a reset lands
    // roughly once in 65,536 bodies and rounds to nothing per op.
    //
    // The two rings live on the heap, as they do in Vigil.  The timed body
    // reads each ring through a Ref, so no test of a Box is in the timed loop.
    bench::add_report(reports, [&] {
        // The row makes no op.  The entry of the op passed the trust ladder
        // one time before the timed loop, as the entry of a recorded op did.
        const OpData d = make_op(0, 1);
        const TraceRing::ValidatedEntry entry = certify_synthetic_entry(d.entry);
        // The run of the records, made once before the timed loop, as an op
        // carries its run.
        const crucible::MetaRun records = crucible::mint_checked_meta_run(d.records->view());
        // Each door of the ring and of the log of the bench opens the side
        // of the door for one call (test/trace_rig.h), as record_op opens
        // the two producer sides of a Vigil.  The body is forced inline: the
        // harness has two timed loops, and the inliner can put the body into
        // the one and call it from the other.  The call adds 3 ns to the row.
        return report_on_ring_and_log(
            ::foundation::effects::testing::test().alloc, [&](auto const ring, auto const log) {
                return bench::Run("record leaf [2 appends, no drainer]")
                    .core(record_core_of(cores))
                    .measure([&] [[gnu::always_inline]] () {
                        MetaIndex meta_start = log->try_append(records);
                        if (!meta_start.is_valid()) [[unlikely]] {
                            log->reset();
                            meta_start = log->try_append(records);
                        }
                        if (!ring->try_append(entry, meta_start, ScopeHash{}, CallsiteHash{})) [[unlikely]] {
                            ring->reset();
                        }
                    });
            });
    }());

    // ── The recording leaf, ring guaranteed to have room ────────────
    //
    // record_op is the whole of what dispatch_op does in RECORD mode
    // besides the mode test, so the pair of cases below brackets the leaf
    // from underneath and from the caller's side.
    bench::add_report(reports, [&] {
        Vigil vigil = make_vigil(cores);
        start_pipeline(vigil);
        auto d = make_op(0, 1);
        uint64_t refused = 0;
        uint64_t tick = 0;
        auto report = bench::Run("record_op [2 metas, ring has room]")
                          .warmup(RECORD_WARMUP)
                          .samples(RECORD_SAMPLES)
                          .batch(RECORD_BATCH)
                          .core(record_core_of(cores))
                          .measure([&] {
                              // Same non-repeating stream as the dispatch_op case below, so the
                              // difference between the two reports is that case's mode test and
                              // pending-region check and nothing else.
                              const TraceRing::SealedEntry entry = seal_body_entry(SchemaHash{0x1000000u + tick++});
                              const bool took = vigil.record_op(certify_synthetic_op(entry, d.records));
                              refused += static_cast<uint64_t>(!took);
                              bench::do_not_optimize(took);
                          });
        if (refused != 0) {
            ::fixy::fatal("bench_record_leaf: {} of {} appends were refused. The ring filled, so "
                          "this case measured the reject path. Lower RECORD_SAMPLES.",
                          refused, RECORD_BODIES);
        }
        bench::print_thread_cpus("record_op [2 metas, ring has room]");
        return report;
    }());

    // Holding dispatch_op in RECORD mode takes a stream with no period in
    // it. Feeding one op over and over is what a first draft does, and the
    // detector reads the repetition as an iteration, builds a region and
    // flips the Vigil to COMPILED after about 128 calls — after which this
    // case would be measuring the compiled leaf twice under two names. A
    // schema hash that never repeats gives the detector nothing to confirm.
    //
    // The hash only travels: nothing on the recording path looks it up, and
    // the detector that reads it runs on the background thread. The cost
    // this adds to the body is the build of the entry with the new hash in
    // the storage of its seal.
    bench::add_report(reports, [&] {
        Vigil vigil = make_vigil(cores);
        start_pipeline(vigil);
        auto d = make_op(0, 1);
        uint64_t tick = 0;
        uint64_t recorded = 0;
        auto report = bench::Run("dispatch_op [RECORD leaf, ring has room]")
                          .warmup(RECORD_WARMUP)
                          .samples(RECORD_SAMPLES)
                          .batch(RECORD_BATCH)
                          .core(record_core_of(cores))
                          .measure([&] {
                              const TraceRing::SealedEntry entry = seal_body_entry(SchemaHash{0x1000000u + tick++});
                              const auto r = vigil.dispatch_op(certify_synthetic_op(entry, d.records));
                              recorded += static_cast<uint64_t>(r.is_record());
                              bench::do_not_optimize(r);
                          });
        // The count is the instrument, not the ring's head: the background
        // thread resets the ring, so head is a level rather than a total and
        // reads far below the number of ops that went through it.
        const uint64_t bodies = RECORD_BODIES;
        if (recorded < bodies) {
            ::fixy::fatal("bench_record_leaf: only {} of {} calls took the RECORD path ({}%). The "
                          "Vigil switched to COMPILED mid-run, so this case stopped measuring the "
                          "recording leaf.",
                          recorded, bodies,
                          ::fixy::Fixed<1>{100.0 * static_cast<double>(recorded) / static_cast<double>(bodies)});
        }
        bench::print_thread_cpus("dispatch_op [RECORD leaf, ring has room]");
        return report;
    }());

    // ── The recording leaf in a later lap of the log ────────────────
    bench::add_report(reports, report_later_lap(
                                   cores, "dispatch_op [RECORD leaf, later lap of the log]",
                                   [](SchemaHash schema_hash) noexcept { return seal_body_entry(schema_hash); },
                                   [](Vigil&) noexcept {}));
    const ScalarTail tail = tail_of_sizes();
    bench::add_report(reports, report_later_lap(
                                   cores, "dispatch_op [RECORD leaf, 8 sizes with a tail, later lap]",
                                   [](SchemaHash schema_hash) noexcept { return seal_sizes_entry(schema_hash); },
                                   [&tail](Vigil& vigil) noexcept {
                                       vigil.op_record_stack(vigil.mint_producer_context()).give_live_tail(tail);
                                   }));

    // ── The shadow-dispatch leaf ────────────────────────────────────
    //
    // COMPILED mode returns a shadow handle without touching the ring, so
    // this one carries no capacity constraint and runs at the harness's
    // own defaults.
    bench::add_report(reports, [&] {
        Vigil vigil = make_vigil(cores);
        setup_compiled_vigil(vigil);
        // An op does not move, so each op is built in its place in a heap
        // array (OpData).  The body holds a View of a fixed extent of the
        // array by value, so it reads an op with one load and no check.
        const ::fixy::HeapArray<OpData> ops = ::fixy::mint_heap_array_with<OpData>(
            ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<OpData>::constant<NUM_OPS>(),
            [](std::size_t position) noexcept { return make_op(10, static_cast<uint32_t>(position)); });
        const ::fixy::View<OpData const, NUM_OPS> cycle =
            ops.view().window<NUM_OPS>(0).expect("the array holds NUM_OPS ops");

        OpSlot slot = ::fixy::index<0>();
        bench::Report report =
            bench::Run("dispatch_op [COMPILED leaf, cyclic]").core(record_core_of(cores)).measure([&, cycle] {
                const OpData& d = cycle.at(slot);
                bench::do_not_optimize(vigil.dispatch_op(certify_synthetic_op(d.entry, d.records)));
                slot = next_in_cycle(slot);
            });
        bench::print_thread_cpus("dispatch_op [COMPILED leaf, cyclic]");
        return report;
    }());

    // ── The burst into new segments of the metadata log ─────────────
    bench::add_report(reports, report_burst(cores));

    bench::emit_reports_text(reports.view());
    // The JSON tail comes last on each path, because the reader reads each
    // line after its marker.
    const bench::JsonTail json = bench::env_json();

    // ── Gate ────────────────────────────────────────────────────────

    // The baseline of the hardware tier of this host (bench/CMakeLists.txt).  A tier with no baseline file measures,
    // prints its numbers above and passes.  A baseline file that gives no row fails, because it gates nothing.
    using ::fixy::Align;
    using ::fixy::Fixed;
    using ::fixy::Padded;
    using ::fixy::Sink;
    using ::fixy::TextView;
    const Baseline baseline = read_baseline(CRUCIBLE_RECORD_LEAF_BASELINE);
    const bool has_baseline_file = baseline.file == BaselineFile::Present;
    if (baseline.rows.size() == 0) {
        ::fixy::report(Sink::Err,
                       "\nbench_record_leaf: {} '{}', the baseline of the tier '{}' of this host.  The gate "
                       "judges nothing, and the run {}.\n",
                       has_baseline_file ? TextView{"no row in"} : TextView{"no file at"},
                       TextView{CRUCIBLE_RECORD_LEAF_BASELINE}, TextView{CRUCIBLE_RECORD_LEAF_TIER},
                       has_baseline_file ? TextView{"fails"} : TextView{"passes"});
        bench::emit_reports_json(reports.view(), json);
        return has_baseline_file ? 1 : 0;
    }

    bench::print("\n=== gate (ceiling = baseline x {}) ===\n", Fixed<2>{kTolerance});
    int failures = 0;
    int skipped = 0;
    for (const auto& report : reports) {
        ::fixy::Option<Ceiling> want{};
        for (const Ceiling& c : baseline.rows)
            if (c.name == report.name) want = ::fixy::some(c);
        if (want.is_none()) {
            bench::print("  {} NO-BASELINE\n", Padded<44, Align::Left>{report.name.view()});
            failures++;
            continue;
        }
        const Ceiling ceiling = std::move(want).value_or(Ceiling{});
        if (!ceiling.gate) {
            bench::print("  {} ADVISORY  p50 {} ns   p99 {} ns   (recorded {} / {})\n",
                         Padded<44, Align::Left>{report.name.view()}, Fixed<2, 8>{report.pct.p50},
                         Fixed<2, 8>{report.pct.p99}, Fixed<2, 6>{ceiling.p50_ns}, Fixed<2, 6>{ceiling.p99_ns});
            continue;
        }
        if (report.drift_flag) {
            bench::print("  {} SKIP      the run drifted {}% between its first and second half; "
                         "the machine changed under it\n",
                         Padded<44, Align::Left>{report.name.view()}, Fixed<1>{report.drift_pct});
            skipped++;
            continue;
        }
        const double p50_max = ceiling.p50_ns * kTolerance;
        const double p99_max = ceiling.p99_ns * kTolerance;
        const bool ok = report.pct.p50 <= p50_max && (!kGateOnP99 || report.pct.p99 <= p99_max);
        bench::print("  {} {}  p50 {} / {} ns   p99 {} (recorded {}, not gated)\n",
                     Padded<44, Align::Left>{report.name.view()}, ok ? TextView{"PASS"} : TextView{"FAIL"},
                     Fixed<2, 6>{report.pct.p50}, Fixed<2, 6>{p50_max}, Fixed<2, 6>{report.pct.p99},
                     Fixed<2, 6>{ceiling.p99_ns});
        if (!ok) failures++;
    }

    bench::print("=== verdict: {} ({} failed, {} skipped for drift) ===\n",
                 failures == 0 ? TextView{"PASS"} : TextView{"FAIL"}, failures, skipped);
    bench::emit_reports_json(reports.view(), json);
    return failures == 0 ? 0 : 1;
}
