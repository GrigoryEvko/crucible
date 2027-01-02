// Vigil::dispatch_op() and related hot-path benchmark suite.
//
// Measures the full per-op pipeline:
//   • Sub-component baselines — TraceRing / MetaLog / PoolAllocator primitives
//   • Isolated ReplayEngine + CrucibleContext (no Vigil wrapper)
//   • record_op (MetaLog + TraceRing) on its own
//   • dispatch_op in every mode: RECORDING, COMPILED steady, COMPILED + output,
//     compiled match-only, full 8-op iteration including auto-reset
//   • Divergence cold-path (end-to-end: fresh setup + divergent dispatch)
//   • RegionCache::find_alternate
//
// Target latencies (x86-64, GCC 16 -O3):
//   COMPILED path:  ~2-5 ns/op
//   RECORDING path: ~15 ns/op
//   Alignment:      ~20 ns/op (cold, amortized across K=5 ops)
//   Divergence:     ~50-200 ns (pure dispatch); end-to-end dominated by
//                   setup_compiled_vigil which is milliseconds.

#include "bench_harness.h"
#include "../test/context_rig.h"
#include "../test/trace_rig.h"
#include "../vessel/torch/entry_slots.h"
#include "../vessel/torch/vessel_api.h"

#include <foundation/effects/Effect.h>
#include <crucible/Vigil.h>

#include <bit>
#include <cstdint>

using namespace crucible;

namespace {

// The views of the replay chain are minted on the thread that holds a
// Vigil's producer claim.  The benches that drive the chain without a
// Vigil take that context from the test door.
[[nodiscard]] constexpr VigilFgCtx grant_foreground() noexcept {
    return ::foundation::effects::testing::foreground<Vigil>();
}

// The cores of a run (bench/bench_harness.h).  The measuring thread of each
// row takes the core of slot 0.  A Vigil starts its pipeline thread and its
// four stages with the cores of slots 1 to 5 as their mask, so no thread of
// the pipeline shares the core of the measuring thread.  The pipeline thread
// starts on one of these cores, and each stage takes a core of its own
// (fixy/concurrent/StageCpus.h), so the five threads wait on no run queue.
// A thread that starts on an isolated core stays on the core of the thread
// that started it: a Vigil made on the measuring core keeps its pipeline
// there, and the harness marks each record row not valid, because the
// pipeline takes that core for milliseconds of the sampled loop.
// bench/CMakeLists.txt states CORES 6.  A run with no claim, such as the run
// of ctest, has no core for slot 1, and the pipeline keeps the affinity of
// the process.
[[nodiscard]] Vigil make_vigil(::fixy::AffinityMask const& pipeline_cores, ReplayUse use = ReplayUse::follow) {
    return bench::run_on_cores(pipeline_cores, [use] {
        return mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()},
                          Vigil::Config{.replay_use = use});
    });
}

// The result of body(vigil) on a Vigil in a Box, as the product holds it.  A
// Vigil has some 80 KB, and GCC puts the frame of each row into the one frame
// of main.  The body gets a reference, so a timed loop makes no test of the Box.
template <class Result = bench::Report, class Body>
[[nodiscard]] Result with_boxed_vigil(::fixy::AffinityMask const& pipeline_cores, Body const& body) {
    ::fixy::Box<Vigil> box =
        ::fixy::mint_box_built<Vigil>(::foundation::effects::testing::test().alloc,
                                      [&pipeline_cores]() noexcept { return make_vigil(pipeline_cores); });
    return body(*box);
}

// The most records of each kind of an op of this file: one input and one
// output.
constexpr uint32_t kRecordCeiling = 1;

// Certifies an Entry this file built field by field, so it can reach
// record_op and dispatch_op, which take the second trust tag.  The cases
// model the record of a native kernel, so the entry takes the door of that
// path: the ceiling door of the trust ladder, which proves at compile time
// that the ladder admits each entry with at most kRecordCeiling records of
// each kind, and tests the schema hash.
//
// The three helpers of an op are inline in each timed body.  A body with a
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

// The same for an entry with no records.
[[nodiscard]] CRUCIBLE_INLINE ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const& entry
                                                               CRUCIBLE_LIFETIMEBOUND) noexcept {
    return crucible::mint_validated_op(certify_synthetic_entry(entry))
        .expect("the entry of an op with no records counts no tensor");
}
ValidatedOp certify_synthetic_op(TraceRing::SealedEntry const&&) =
    delete("the op keeps a Ref of the sealed entry, and a temporary sealed entry ends before the op");

// ── Constants ──────────────────────────────────────────────────────

constexpr uint32_t NUM_OPS = 8;
constexpr uint32_t K = Vigil::ALIGNMENT_K;  // 5

// A record case appends one op in each body.  The bodies of a case stay below
// the room of the ring, so each body appends and no body times the refusal of
// a full ring.  Eight bodies share one timed region, because one append costs
// less than the timer.
constexpr size_t RECORD_WARMUP = 1000;
constexpr size_t RECORD_SAMPLES = 7000;
constexpr size_t RECORD_BATCH = 8;
constexpr size_t RECORD_BODIES = RECORD_WARMUP + RECORD_SAMPLES * RECORD_BATCH;
static_assert(RECORD_BODIES < TraceRing::CAPACITY,
              "a record case must end before the ring fills, or it times the refusal of a full ring");

constexpr ::fixy::FixedArray<SchemaHash, NUM_OPS> SCHEMA{
    SchemaHash{0x100}, SchemaHash{0x101}, SchemaHash{0x102}, SchemaHash{0x103},
    SchemaHash{0x104}, SchemaHash{0x105}, SchemaHash{0x106}, SchemaHash{0x107},
};
constexpr ::fixy::FixedArray<ShapeHash, NUM_OPS> SHAPE{
    ShapeHash{0x200}, ShapeHash{0x201}, ShapeHash{0x202}, ShapeHash{0x203},
    ShapeHash{0x204}, ShapeHash{0x205}, ShapeHash{0x206}, ShapeHash{0x207},
};

// The record of the configuration that the bench gives the C entry
// crucible_create: the reports FAILURES, no memory helper beside the measured
// thread, the period of each event and no directory of the host profiles
// (CrucibleConfiguration of vessel_api.h).
constexpr CrucibleConfiguration kEntryConfiguration{
    .version = CRUCIBLE_CONFIGURATION_VERSION,
    .size = sizeof(CrucibleConfiguration),
    .perf_reports = CRUCIBLE_PERF_REPORTS_FAILURES,
    .tensor_memory = CRUCIBLE_TENSOR_MEMORY_OF_PYTORCH,
    .memory_helper = CRUCIBLE_MEMORY_HELPER_OFF,
    .pad0 = 0,
    .pmu_period_hardware = 0,
    .pmu_period_dynamic = 0,
    .pmu_period_software = 0,
    .recording_pause_ms = 10000,
    .host_profiles = nullptr,
};

// The position of an op in the cycle of the NUM_OPS ops.
using OpSlot = ::fixy::Index<NUM_OPS>;

// The sealed entries of the bodies of the record rows.  A timed body of such a
// row seals an entry with a new schema hash for each op, so the stream has no
// period.  The build writes each field in the storage of the seal, as the
// product path does, and copies no entry.

// The entry of op 1 of the cycle: one input and one output.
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

// The entry of an op with no tensor, as a profiler hook records it.
[[nodiscard]] CRUCIBLE_INLINE TraceRing::SealedEntry seal_hook_entry(SchemaHash schema_hash) noexcept {
    return TraceRing::SealedEntry{::fixy::build_sealed, [schema_hash]() noexcept {
                                      TraceRing::Entry built{};
                                      built.schema_hash = schema_hash;
                                      built.shape_hash = ShapeHash{0xAAA};
                                      return built;
                                  }};
}

// ── Helpers ────────────────────────────────────────────────────────

// The position after slot in its cycle of Count positions.  A remainder is
// below its divisor, so the optimizer removes the check of the index.
template <std::size_t Count>
[[nodiscard]] ::fixy::Index<Count> next_in_cycle(::fixy::Index<Count> slot) noexcept {
    return ::fixy::Index<Count>::check((slot.raw() + 1) % Count).expect("a remainder is below its divisor");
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
// no byte.  A RECORDING body seals a new entry for each op
// (seal_body_entry), as the product path does.  The product path of the
// vessel mints the op from the one writer of the run of a frame, and these
// bodies mint it from a sealed list, so they are not the product path.  An
// op does not move, so the ops of a cycle live in a heap array (Ops), and a
// body of a cycle reads the ops through a View of a fixed extent (Cycle).
struct OpData {
    TraceRing::SealedEntry entry;
    SealedRecords<2> records;
};

// The tensor that an op after the first one reads.
enum class InputSource : std::uint8_t {
    PreviousOutput,  // the output of the op before it
    Parameter,  // a tensor that no op writes, at one address in each iteration
};

// The ops of a cycle that hold data scalars.
enum class ScalarOps : std::uint8_t {
    Each,
    One,  // the op at kScalarOp alone
};
constexpr uint32_t kScalarOp = 4;

// The scalars of the ops of a cycle past the inline slots of an entry.  An op with such a
// scalar gives its tail to the Vigil before its dispatch.
enum class TailLoad : std::uint8_t {
    None,
    Structural,  // nine structural scalars, as a convolution has
    WithData,  // five structural scalars and then two data scalars, as a fused optimizer step has
};

// How the front end names the storages of a cycle.
enum class BlockNames : std::uint8_t {
    Address,  // by the address alone
    Generation,  // by the count of the data block too, as the allocator of a training step does
};

// What the ops of a cycle hold: the source of their input, the data scalars,
// which the replay of an op binds, the scalars of their tail, and the names of their storages.
struct OpLoad final {
    InputSource source;
    ScalarCount scalars = ::fixy::index<0>();
    ScalarOps scalar_ops = ScalarOps::Each;
    TailLoad tail = TailLoad::None;
    BlockNames names = BlockNames::Address;

    constexpr OpLoad(InputSource input) noexcept : source{input} {}
    constexpr OpLoad(ScalarCount count, ScalarOps ops) noexcept
        : source{InputSource::PreviousOutput}, scalars{count}, scalar_ops{ops} {}
    constexpr OpLoad(TailLoad tail_load) noexcept : source{InputSource::PreviousOutput}, tail{tail_load} {}
    constexpr OpLoad(BlockNames block_names) noexcept : source{InputSource::PreviousOutput}, names{block_names} {}

    // The count of the data scalars of the op at op_idx.
    [[nodiscard]] constexpr ScalarCount scalars_of(uint32_t op_idx) const noexcept {
        return scalar_ops == ScalarOps::Each || op_idx == kScalarOp ? scalars : ScalarCount{::fixy::index<0>()};
    }
};

// Gives the entry count data scalars, in its first slots.
void put_data_scalars(TraceRing::Entry& built, ScalarCount count) noexcept {
    DataSlots data{};
    for (const auto slot : built.scalar_values.indices()) {
        if (slot.raw() >= count.raw()) break;
        built.scalar_values.set(slot, ::fixy::bit_cast<std::int64_t>(0.5));
        built.set_scalar_type(::fixy::wrapping_narrow<uint32_t>(slot.raw()), ScalarType2::FLOAT);
        data = data.with(ScalarSlot{slot}, ScalarRole::DATA);
    }
    built.num_scalar_args = ::fixy::wrapping_narrow<std::uint8_t>(count.raw());
    built.set_data_slots(data);
}

// The scalars of an op with a tail, as the record path of the vessel collects them.
[[nodiscard]] vessel::ScalarArgs<true> tailed_args(TailLoad tail) noexcept {
    vessel::ScalarArgs<true> args{};
    const int64_t structural = tail == TailLoad::Structural ? 9 : 5;
    for (int64_t value = 1; value <= structural; ++value)
        args.push(value, ScalarType2::INT, ScalarRole::STRUCTURAL);
    if (tail == TailLoad::WithData) {
        args.push(::fixy::bit_cast<int64_t>(0.5), ScalarType2::FLOAT, ScalarRole::DATA);
        args.push(::fixy::bit_cast<int64_t>(0.25), ScalarType2::FLOAT, ScalarRole::DATA);
    }
    return args;
}

// Gives the tail of the next op to the Vigil, when the ops of the cycle have one.
void give_tail(Vigil& vigil, OpLoad load) noexcept {
    if (load.tail == TailLoad::None) return;
    vessel::give_scalar_tail(vigil.op_record_stack(vigil.mint_producer_context()), tailed_args(load.tail),
                             vessel::TensorOverflow{});
}

// The iteration whose addresses the parameters have.  No iteration of the
// bench has this number, so no op writes a parameter.
constexpr IterationNumber kParameterIteration{200};

OpData make_op(uint32_t iter, uint32_t op_idx, OpLoad load = InputSource::PreviousOutput) noexcept {
    const OpSlot slot = OpSlot::check(op_idx).expect("the position of an op is below NUM_OPS");
    // The result of an op of the iteration.  The blocks have rising counts from op to op.
    const auto result_of = [iter, load](uint32_t op) noexcept {
        TensorMeta meta = make_meta(fake_address(IterationNumber{iter}, OpPosition{op}));
        if (load.names == BlockNames::Generation)
            meta.storage_generation = StorageGeneration::known(AllocationCount{1 + iter * NUM_OPS + op});
        return meta;
    };
    ::fixy::FixedList<TensorMeta, 2> records{};
    if (op_idx > 0)
        (void)records
            .append(load.source == InputSource::Parameter
                        ? make_meta(fake_address(kParameterIteration, OpPosition{op_idx}))
                        : result_of(op_idx - 1))
            .expect("the list holds the two records of an op");
    (void)records.append(result_of(op_idx)).expect("the list holds the two records of an op");
    return OpData{.entry = TraceRing::SealedEntry{::fixy::build_sealed,
                                                  [&slot, op_idx, load]() noexcept {
                                                      TraceRing::Entry built{};
                                                      built.schema_hash = SCHEMA.at(slot);
                                                      built.shape_hash = SHAPE.at(slot);
                                                      built.num_inputs = (op_idx == 0) ? 0 : 1;
                                                      built.num_outputs = 1;
                                                      if (load.tail == TailLoad::None)
                                                          put_data_scalars(built, load.scalars_of(op_idx));
                                                      else
                                                          vessel::write_scalar_slots(built, tailed_args(load.tail),
                                                                                     vessel::TensorOverflow{});
                                                      return built;
                                                  }},
                  .records = SealedRecords<2>{std::move(records)}};
}

// The ops of one iteration, in the order of the cycle.
using Ops = ::fixy::HeapArray<OpData>;

// The ops of the iteration 10, which the COMPILED rows dispatch after the
// setup of setup_compiled_vigil.  Each op is built in its place.
[[nodiscard]] Ops make_compiled_ops(OpLoad load = InputSource::PreviousOutput) noexcept {
    return ::fixy::mint_heap_array_with<OpData>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<OpData>::constant<NUM_OPS>(),
        [load](std::size_t position) noexcept { return make_op(10, static_cast<uint32_t>(position), load); });
}

// The ops of a cycle as a View of the fixed extent NUM_OPS.  The state of a
// row holds the View by value, so a body reads an op at an OpSlot with no
// check.
using Cycle = ::fixy::View<OpData const, NUM_OPS>;

[[nodiscard]] Cycle cycle_of(Ops const& ops CRUCIBLE_LIFETIMEBOUND) noexcept {
    return ops.view().window<NUM_OPS>(0).expect("the array holds NUM_OPS ops");
}
Cycle cycle_of(Ops const&&) = delete("the View points into the array, and a temporary array ends before the View");

void feed_record(Vigil& vigil, uint32_t iter, OpLoad load) {
    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(iter, i, load);
        give_tail(vigil, load);
        (void)vigil.record_op(certify_synthetic_op(d.entry, d.records));
    }
}

void feed_trigger(Vigil& vigil, uint32_t iter, OpLoad load) {
    for (uint32_t i = 0; i < IterationDetector::K; i++) {
        auto d = make_op(iter, i, load);
        give_tail(vigil, load);
        (void)vigil.record_op(certify_synthetic_op(d.entry, d.records));
    }
}

void wait_region_published(Vigil& vigil) {
    while (!vigil.has_pending_region())
        CRUCIBLE_SPIN_PAUSE;
}

// Aligns the published region with K ops, then dispatches the rest of the
// iteration in COMPILED mode.  Returns the number of results that are not
// the expected ones.  A timed body adds the count up, and a check after the
// measurement reads it.
[[nodiscard]] uint32_t align_and_activate(Vigil& vigil, uint32_t iter, OpLoad load) {
    uint32_t unexpected_results = 0;
    for (uint32_t i = 0; i < K; i++) {
        auto d = make_op(iter, i, load);
        give_tail(vigil, load);
        const auto r = vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
        unexpected_results += static_cast<uint32_t>(r.is_compiled());
    }
    unexpected_results += static_cast<uint32_t>(!vigil.context().is_compiled());

    for (uint32_t i = K; i < NUM_OPS; i++) {
        auto d = make_op(iter, i, load);
        give_tail(vigil, load);
        const auto r = vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
        unexpected_results += static_cast<uint32_t>(r.is_record());
    }
    return unexpected_results;
}

// Build a Vigil in COMPILED mode ready for benchmarking. On return the
// engine is at position 0 and the next dispatch_op is the first MATCH.
// Returns the count of align_and_activate.
[[nodiscard]] uint32_t setup_compiled_vigil(Vigil& vigil, OpLoad load = InputSource::PreviousOutput) {
    feed_record(vigil, 0, load);
    feed_record(vigil, 1, load);
    feed_trigger(vigil, 2, load);
    const ::fixy::TestRunnerCtx waiter{::foundation::effects::testing::test()};
    vigil.flush(waiter).expect("the pipeline of the bench runs");
    wait_region_published(vigil);
    return align_and_activate(vigil, 3, load);
}

// The count of the data scalars that the replay of one iteration binds.
[[nodiscard]] std::size_t count_bound_scalars(Vigil& vigil) {
    return vigil.with_bound_scalars(vigil.mint_producer_context(),
                                    [](::fixy::View<const Vigil::BoundScalar> bound) noexcept { return bound.size(); });
}

// The count of the external slots of the plan that the Vigil replays.
[[nodiscard]] uint32_t count_external_slots(Vigil const& vigil) {
    return vigil.context()
        .with_active_region([](RegionNode const& region) noexcept {
            return region.plan.expect("an active region has a plan")->num_external;
        })
        .expect("the Vigil replays a region");
}

// An op of the rows of a wide region.  Each op of an iteration reads an external tensor of
// its own, as the fill of the gradients of a model with as many parameters does.  The
// address of that tensor is the one of the iteration external.
[[nodiscard]] OpData make_wide_op(uint64_t iter, uint32_t op_idx,
                                  IterationNumber external = kParameterIteration) noexcept {
    const auto address_in = [op_idx](uint64_t iteration) noexcept {
        return SyntheticAddress{((iteration + 1) << 36) + (uint64_t{op_idx} + 1) * 0x1000};
    };
    ::fixy::FixedList<TensorMeta, 2> records{};
    (void)records.append(make_meta(address_in(static_cast<uint32_t>(external))))
        .expect("the list holds the two records of an op");
    (void)records.append(make_meta(address_in(iter))).expect("the list holds the two records of an op");
    return OpData{.entry = TraceRing::SealedEntry{::fixy::build_sealed,
                                                  [op_idx]() noexcept {
                                                      TraceRing::Entry built{};
                                                      built.schema_hash = SchemaHash{0x5000 + uint64_t{op_idx}};
                                                      built.shape_hash = SHAPE.at(::fixy::index<1>());
                                                      built.num_inputs = 1;
                                                      built.num_outputs = 1;
                                                      return built;
                                                  }},
                  .records = SealedRecords<2>{std::move(records)}};
}

// Records the iterations 0 to 2 of a region of num_ops wide ops, and waits for the region.
void publish_wide_region(Vigil& vigil, uint32_t num_ops) {
    const auto record = [&vigil](uint64_t iter, uint32_t count) {
        for (uint32_t op = 0; op < count; ++op) {
            const OpData d = make_wide_op(iter, op);
            CRUCIBLE_BENCH_CHECK(vigil.record_op(certify_synthetic_op(d.entry, d.records)));
        }
    };
    record(0, num_ops);
    record(1, num_ops);
    record(2, IterationDetector::K);
    vigil.flush(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}).expect("the pipeline of the bench runs");
    wait_region_published(vigil);
}

// The time of the op at which a Vigil starts the first replay of a region of num_ops ops, in
// ns.  The producer builds the pool there and gives each external slot its storage, so the
// program stops for that time.  The rows at three sizes show how it grows.
[[nodiscard]] double first_replay_ns(Vigil& vigil, uint32_t num_ops) {
    publish_wide_region(vigil, num_ops);
    uint64_t largest = 0;
    for (uint32_t op = 0; op < K; ++op) {
        const OpData d = make_wide_op(3, op);
        const uint64_t start = bench::rdtsc_start();
        bench::do_not_optimize(vigil.dispatch_op(certify_synthetic_op(d.entry, d.records)));
        largest = ::fixy::max(largest, bench::rdtsc_end() - start);
    }
    CRUCIBLE_BENCH_CHECK(count_external_slots(vigil) == num_ops);
    return static_cast<double>(largest) * bench::Timer::ns_per_cycle();
}

[[nodiscard]] bench::Report report_first_replay(::fixy::AffinityMask const& pipeline_cores, ::fixy::TextView name,
                                                uint32_t num_ops) {
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<double>::constant<5>(),
        [&pipeline_cores, num_ops](std::size_t) noexcept {
            return with_boxed_vigil<double>(
                pipeline_cores, [num_ops](Vigil& vigil) noexcept { return first_replay_ns(vigil, num_ops); });
        });
    return bench::report_of_samples(bench::name_of(name), ::fixy::ElementCount{1}, samples);
}

// Whether the external tensors of a wide region keep their storages from one iteration to
// the next, as parameters do, or each one takes another storage, as the gradients that a
// step makes again.
enum class WideStorages : std::uint8_t {
    Stay,
    Change,
};

// The state of a row that replays a region of num_ops wide ops: a Vigil that stands between
// two iterations, and the ops of two iterations, which the row runs in turns.
struct WideReplay {
    Vigil vigil;
    uint32_t unexpected_results = 0;
    Ops const ops;
    std::size_t position = 0;

    WideReplay(uint32_t num_ops, WideStorages storages, ::fixy::AffinityMask const& pipeline_cores) noexcept
        : vigil{make_vigil(pipeline_cores)},
          ops{::fixy::mint_heap_array_with<OpData>(
              ::foundation::effects::testing::test().alloc,
              ::fixy::HeapCount<OpData>::expect_fits(std::size_t{2} * num_ops,
                                                     "the ops of two iterations fit the heap"),
              [num_ops, storages](std::size_t place) noexcept {
                  const uint32_t turn = place < num_ops ? 0 : 1;
                  const uint32_t op = ::fixy::narrow<uint32_t>(place % num_ops).expect("an op is below num_ops");
                  const uint32_t external =
                      static_cast<uint32_t>(kParameterIteration) + (storages == WideStorages::Change ? turn : 0);
                  return make_wide_op(4 + turn, op, IterationNumber{external});
              })} {
        publish_wide_region(vigil, num_ops);
        for (uint32_t op = 0; op < num_ops; ++op) {
            const OpData d = make_wide_op(3, op);
            const DispatchResult result = vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
            unexpected_results += static_cast<uint32_t>(result.is_compiled() != (op >= K));
        }
    }
};

[[nodiscard]] bench::Report report_wide_replay(::fixy::AffinityMask const& pipeline_cores, ::fixy::TextView name,
                                               uint32_t num_ops, WideStorages storages) {
    auto home = bench::build_row_home(
        [&pipeline_cores, num_ops, storages]() noexcept { return WideReplay{num_ops, storages, pipeline_cores}; },
        [](WideReplay& row) noexcept {
            for (const OpData& d : row.ops.view().window(row.position, 1).expect("the position is below the ops")) {
                const DispatchResult result = row.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
                row.unexpected_results += static_cast<uint32_t>(result.is_record());
            }
            row.position = row.position + 1 == row.ops.size() ? 0 : row.position + 1;
        });
    bench::Report report = bench::run(name, *home);
    CRUCIBLE_BENCH_CHECK(home->state.unexpected_results == 0);
    CRUCIBLE_BENCH_CHECK(count_external_slots(home->state.vigil) == num_ops);
    return report;
}

// The state of a COMPILED row in its home (bench::RowHome): a Vigil that
// replays the region of the ops of the iteration 10, the count of the
// unexpected results of its setup, the ops and their cycle.  The members are
// built in this order, so the setup runs before the ops are made.  The cycle is a
// View of the ops, so no code can give the ops a new array.
struct CompiledVigil {
    Vigil vigil;
    uint32_t unexpected_results;
    Ops const ops;
    Cycle cycle;

    CompiledVigil(OpLoad load, ::fixy::AffinityMask const& pipeline_cores) noexcept
        : vigil{make_vigil(pipeline_cores)},
          unexpected_results{setup_compiled_vigil(vigil, load)},
          ops{make_compiled_ops(load)},
          cycle{cycle_of(ops)} {}
};

// The body of a row of one iteration: a dispatch of each op of the cycle.  It is
// a function of its own.  Inlined into the timed loop, it takes the large frame
// of the harness, and the row then times that frame too.
constexpr auto dispatch_cycle = [] [[gnu::noinline]] (CompiledVigil & row) noexcept {
    for (const OpData& d : row.cycle) {
        auto r = row.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
        bench::do_not_optimize(r);
    }
};

// A COMPILED row whose iterations have new blocks: the ops of some iterations, one after the
// other.  At the end of the ops, the counts of the blocks start again.
constexpr uint32_t kBlockIterations = 16;
struct CompiledWithNewBlocks {
    Vigil vigil;
    uint32_t unexpected_results;
    Ops const ops;
    uint32_t iteration = 0;

    CompiledWithNewBlocks(ReplayUse use, ::fixy::AffinityMask const& pipeline_cores) noexcept
        : vigil{make_vigil(pipeline_cores, use)},
          unexpected_results{setup_compiled_vigil(vigil, BlockNames::Generation)},
          ops{::fixy::mint_heap_array_with<OpData>(
              ::foundation::effects::testing::test().alloc,
              ::fixy::HeapCount<OpData>::constant<kBlockIterations * NUM_OPS>(), [](std::size_t position) noexcept {
                  const uint32_t op = ::fixy::narrow<uint32_t>(position).expect("the row has few ops");
                  return make_op(10 + op / NUM_OPS, op % NUM_OPS, BlockNames::Generation);
              })} {}
};

// The body of the row: a dispatch of each op of the next iteration.
constexpr auto dispatch_new_blocks = [] [[gnu::noinline]] (CompiledWithNewBlocks & row) noexcept {
    for (const OpData& d :
         row.ops.view().window(row.iteration * NUM_OPS, NUM_OPS).expect("the row holds each iteration")) {
        auto r = row.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
        bench::do_not_optimize(r);
    }
    row.iteration = (row.iteration + 1) % kBlockIterations;
};

// A COMPILED row whose ops have a tail.  It holds the claim of the producer, as the adapter
// holds it for a whole window, and the scalars that the adapter collects for each op.
struct CompiledWithTail {
    CompiledVigil compiled;
    VigilFgCtx fg;
    vessel::ScalarArgs<true> args;

    CompiledWithTail(TailLoad tail, ::fixy::AffinityMask const& pipeline_cores) noexcept
        : compiled{tail, pipeline_cores}, fg{compiled.vigil.mint_producer_context()}, args{tailed_args(tail)} {}
};

// The body of a row of one iteration of ops with a tail: the give of the tail and the
// dispatch of each op.
constexpr auto dispatch_tailed_cycle = [] [[gnu::noinline]] (CompiledWithTail & row) noexcept {
    for (const OpData& d : row.compiled.cycle) {
        vessel::give_scalar_tail(row.compiled.vigil.op_record_stack(row.fg), row.args, vessel::TensorOverflow{});
        auto r = row.compiled.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
        bench::do_not_optimize(r);
    }
};

// A COMPILED row that dispatches the op at a position of the cycle in each
// call of its body.
struct CompiledAtSlot {
    CompiledVigil compiled;
    OpSlot slot;
};

// The position of a row that runs over the ops before the last op.
using LeadSlot = ::fixy::Index<NUM_OPS - 1>;

// A COMPILED row whose position runs over the ops before the last op.
struct CompiledAtLead {
    CompiledVigil compiled;
    LeadSlot slot;
};

// A COMPILED row that reads the output of each op.  It holds the claim of
// the producer, as the adapter holds it for a whole window, so the body
// times the read of the pointer and not the claim.
struct CompiledWithOutput {
    CompiledVigil compiled;
    VigilFgCtx fg;
    OpSlot slot;

    explicit CompiledWithOutput(::fixy::AffinityMask const& pipeline_cores) noexcept
        : compiled{InputSource::PreviousOutput, pipeline_cores},
          fg{compiled.vigil.mint_producer_context()},
          slot{::fixy::index<0>()} {}
};

// The benches below measure a plan for one CPU device with no distribution,
// which is what MemoryPlan and TensorSlot give by default.  The arena gives
// raw storage, so a plan that the setup does not construct holds the bytes
// that the arena held before.  Each slot is a copy of the fill value of its
// array.
void check_single_cpu_plan(const MemoryPlan& plan) {
    CRUCIBLE_BENCH_CHECK(plan.device_type == DeviceType::CPU && plan.device_idx == -1);
    CRUCIBLE_BENCH_CHECK(plan.rank == -1 && plan.world_size == 0 && plan.device_capability == 0);
}

void check_cpu_slot(const TensorSlot& slot) {
    CRUCIBLE_BENCH_CHECK(slot.device_type == DeviceType::CPU && slot.device_idx == -1);
    CRUCIBLE_BENCH_CHECK(slot.layout == Layout::Strided);
}

// ── Reusable BenchRegion for isolated engine/context/region-cache runs ──
//
// Build a full RegionNode with valid TensorMetas, slot IDs, and a
// MemoryPlan. compute_content_hash reads input_metas/output_metas, so
// we allocate those too — even though the pointers we write through
// fake_ptr don't point at real storage.
//
// The ops, their arrays, the region and the slots are in dag_arena.  The
// plan is in arena.  The region has one op for each schema hash, and the
// shape hashes have the same count.
struct BenchRegion {
    ::foundation::effects::Test test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> dag_arena =
        ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16});
    DagRef<RegionNode> region;

    BenchRegion(::fixy::View<const SchemaHash> schemas, ::fixy::View<const ShapeHash> shapes)
        : region{make_ops_region_(schemas, shapes)} {
        check_single_cpu_plan(*region->plan.expect("the region of the bench has a plan"));
    }

private:
    // The region of one op for each pair of hashes, with a plan of one slot
    // for each op.  Op i reads the output of op i - 1.
    [[nodiscard]] DagRef<RegionNode> make_ops_region_(::fixy::View<const SchemaHash> schemas,
                                                      ::fixy::View<const ShapeHash> shapes) {
        CRUCIBLE_BENCH_CHECK(schemas.size() == shapes.size());
        // One frame on dag_arena builds the ops, their arrays, the plan, its
        // slots and the region.
        return ::foundation::core::with_arena_frame(
            dag_arena, [alloc = test.alloc, schemas, shapes](auto& frame) noexcept {
                const auto n_ops = static_cast<uint32_t>(schemas.size());
                auto ops_run = make_op_run(alloc, frame, n_ops);
                // A plain View of an arena run: the View carries no brand of its arena.
                const ::fixy::View<TraceEntry> ops = ops_run.view();
                for (uint32_t i = 0; i < n_ops; i++) {
                    TraceEntry& op = *ops.get(i).expect("i is below n_ops");
                    op.schema_hash = *schemas.get(i).expect("i is below the count of the schema hashes");
                    op.shape_hash = *shapes.get(i).expect("i is below the count of the shape hashes");
                    TensorMeta meta{};
                    meta.set_shape(vector_tensor_shape(tensor_dim(1024)));
                    meta.dtype = ScalarType::Float;
                    const auto holder = hold_op(ops_run, i);
                    if (i > 0) {
                        const auto input_metas_run = frame.array(alloc, 1, meta);
                        const auto sources_run = frame.array(alloc, 1, StorageSource{});
                        const auto input_slots_run = frame.array(alloc, 1, SlotId{i - 1});
                        TraceEntry::set_inputs(frame, holder, input_metas_run, sources_run, input_slots_run);
                    }
                    const auto output_metas_run = frame.array(alloc, 1, meta);
                    const auto output_slots_run = frame.array(alloc, 1, SlotId{i});
                    TraceEntry::set_outputs(frame, holder, output_metas_run, frame.array(alloc, 1, StorageSource{}),
                                            output_slots_run);
                }
                const auto made = make_region(alloc, frame, ops_run);

                auto slots_run = frame.template array<TensorSlot>(alloc, n_ops, TensorSlot{});
                uint32_t position = 0;
                for (TensorSlot& slot : slots_run.view()) {
                    slot.offset_bytes = position * 4096;
                    slot.nbytes = 4096;
                    slot.slot_id = SlotId{position};
                    slot.birth_op = OpIndex{position};
                    slot.death_op = OpIndex{position < n_ops - 1 ? position + 1 : position};
                    slot.dtype = ScalarType::Float;
                    slot.is_external = false;
                    check_cpu_slot(slot);
                    position++;
                }
                const auto plan = frame.template make<MemoryPlan>(alloc);
                frame.store(plan, &MemoryPlan::slots, slots_run);
                plan->num_external = 0;
                plan->pool_bytes = n_ops * 4096;
                frame.store(made, &RegionNode::plan, plan);
                return made.weaken();
            });
    }
};

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    const bench::JsonTail json = bench::env_json();
    // The cores of the pipeline of each Vigil, read before the first Run (make_vigil).
    const ::fixy::AffinityMask pipeline_cores = bench::Cores::of_calling_thread().from_slot(bench::ThreadSlot{1});

    bench::print("=== dispatch ===\n");
    bench::print("  sizeof(Vigil)            : {} B\n", sizeof(Vigil));
    bench::print("  sizeof(CrucibleContext)  : {} B\n", sizeof(CrucibleContext));
    bench::print("  sizeof(ReplayEngine)     : {} B\n", sizeof(ReplayEngine));
    bench::print("  sizeof(TraceRing::Entry) : {} B\n", sizeof(TraceRing::Entry));
    bench::print("  sizeof(TensorMeta)       : {} B\n\n", sizeof(TensorMeta));

    // The 37 rows of this function.
    ::fixy::FixedList<bench::Report, 37> reports{};

    // ── Sub-component baselines ────────────────────────────────────
    bench::print("--- sub-component baselines ---\n");

    bench::add_report(reports, [&] {
        // A TraceRing is about 5.3 MB, and the stack is 8 MB.  A second
        // large local in a sibling IIFE, or the frame of main when GCC inlines
        // each IIFE into it at -O3, goes past the guard page of the stack.
        // So the ring lives on the heap, as it does in Vigil.  The row runs in
        // the frame of the Box, and the timed body reads the ring through the
        // reference of the frame, so no test of the Box is in the timed loop.
        // A report owns its samples, so it is no result of a frame: the body
        // moves it into r.
        ::fixy::Box<crucible::test::OpenRing> ring_box =
            ::fixy::mint_box<crucible::test::OpenRing>(::foundation::effects::testing::test().alloc);
        TraceRing::Entry entry{};
        entry.schema_hash = SchemaHash{0x100};
        entry.shape_hash = ShapeHash{0x200};
        entry.num_inputs = 1;
        entry.num_outputs = 1;
        bench::Report r{};
        // The entry passes the trust ladder one time before the loop.
        crucible::test::with_test_entry(entry, [&ring_box, &r](TraceRing::ValidatedEntry validated) noexcept {
            ring_box = ::fixy::with_mut(std::move(ring_box), [validated, &r](crucible::test::OpenRing& ring) noexcept {
                r = bench::run("TraceRing::try_append (validated, reset-on-full)", [&] {
                    if (!ring.try_append(validated)) [[unlikely]]
                        ring.reset();
                    bench::do_not_optimize(ring);
                });
            });
        });
        return r;
    }());

    bench::add_report(reports, [&] {
        crucible::test::OpenLog meta_log{};
        ::fixy::FixedArray<TensorMeta, 2> metas{
            make_meta(fake_address(IterationNumber{0}, OpPosition{0})),
            make_meta(fake_address(IterationNumber{0}, OpPosition{1})),
        };
        // One lap of appends makes each page of the ring resident, as the
        // provisioner of a Vigil does ahead of the head, and the reset
        // empties the log again.
        while (meta_log.try_append(crucible::mint_meta_run(metas.view())).is_valid()) {}
        meta_log.reset();
        // A full log refuses each append, so the row empties the log at the
        // first refusal, and it times the append and not the refusal.
        return bench::run("MetaLog::try_append (2 metas)", [&] {
            bench::do_not_optimize(meta_log);
            auto idx = meta_log.try_append(crucible::mint_meta_run(metas.view()));
            bench::do_not_optimize(idx);
            if (!idx.is_valid()) meta_log.reset();
        });
    }());

    bench::add_report(reports, [&] {
        auto test = ::foundation::effects::testing::test();
        ::fixy::BumpArena<DagArena> arena =
            ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16});
        constexpr uint32_t NSLOTS = 16;
        // One frame on the arena builds the slots and the plan.
        const DagRef<MemoryPlan const> plan =
            ::foundation::core::with_arena_frame(arena, [alloc = test.alloc](auto& frame) noexcept {
                auto slots_run = frame.template array<TensorSlot>(alloc, NSLOTS, TensorSlot{});
                uint32_t i = 0;
                for (TensorSlot& slot : slots_run.view()) {
                    slot.offset_bytes = i * 256;
                    slot.nbytes = 256;
                    slot.slot_id = SlotId{i};
                    slot.birth_op = OpIndex{0};
                    slot.death_op = OpIndex{0};
                    slot.dtype = ScalarType::Float;
                    slot.is_external = false;
                    check_cpu_slot(slot);
                    i++;
                }
                const auto made = frame.template make<MemoryPlan>(alloc);
                frame.store(made, &MemoryPlan::slots, slots_run);
                made->num_external = 0;
                made->pool_bytes = NSLOTS * 256;
                return DagRef<MemoryPlan const>{made.weaken()};
            });
        check_single_cpu_plan(*plan);

        PoolAllocator pool;
        auto const alloc = ::foundation::effects::testing::test().alloc;
        pool.init(alloc, *plan).expect("the host gives the table of the slots");

        uint32_t slot_idx = 0;
        auto const pv = pool.back(alloc, *plan).expect("the host gives the block of the pool");
        auto r = bench::run("PoolAllocator::slot_ptr (cyclic, N=16)", [&] {
            bench::do_not_optimize(pool.slot_ptr(SlotId{slot_idx}, pv));
            slot_idx = (slot_idx + 1) & (NSLOTS - 1);
        });
        pool.destroy();
        return r;
    }());

    bench::add_report(reports, with_boxed_vigil(pipeline_cores, [](Vigil& vigil) noexcept {
                          CRUCIBLE_BENCH_CHECK(setup_compiled_vigil(vigil) == 0);
                          return bench::run("Vigil::is_compiled() [true]", [&] {
                              bench::do_not_optimize(vigil);
                              bench::do_not_optimize(vigil.context().is_compiled());
                          });
                      }));

    // ── Isolated engine / context ──────────────────────────────────
    bench::print("\n--- isolated engine/context ---\n");

    bench::add_report(reports, [&] {
        BenchRegion br{SCHEMA.view(), SHAPE.view()};
        crucible::test::LeaseRig leases{br.test.alloc, br.region};
        CrucibleContext engine_owner{br.test.alloc, leases.held};
        engine_owner.activate(leases.source()).expect("the host gives the pool of the bench region");
        ReplayEngine& engine = engine_owner.engine(br.test);
        auto av = engine.mint_active_view(grant_foreground()).expect("a region binds the engine");

        // At the end of the cycle the engine starts the region again.
        OpSlot slot = ::fixy::index<0>();
        auto r = bench::run("ReplayEngine::advance (cyclic, 8 ops)", [&] {
            bench::do_not_optimize(engine);
            auto s = engine.advance(SCHEMA.at(slot), SHAPE.at(slot), av);
            bench::do_not_optimize(s);
            ::fixy::Option<OpSlot> next = OpSlot::check(slot.raw() + 1);
            if (next.is_none()) engine.reset(av);
            slot = std::move(next).value_or(OpSlot{::fixy::index<0>()});
        });
        return r;
    }());

    bench::add_report(reports, [&] {
        BenchRegion br{SCHEMA.view(), SHAPE.view()};
        crucible::test::LeaseRig leases{::foundation::effects::testing::test().alloc, br.region};
        CrucibleContext ctx{::foundation::effects::testing::test().alloc, leases.held};
        ctx.activate(leases.source()).expect("the host gives the pool of the bench region");

        // Each op opens one compiled scope, as a dispatch of the Vigil does.  The
        // body gives the step to the sink, as the row of the engine does, and the
        // row sinks only the bool of the answer.  A sink of the answer itself
        // writes an Option of the step to memory for each op, and the row then
        // measures that copy and not the scope.
        OpSlot slot = ::fixy::index<0>();
        auto r = bench::run("CrucibleContext::advance (cyclic, 8 ops)", [&] {
            bench::do_not_optimize(ctx);
            const bool is_replayed = ctx.with_compiled([schema = SCHEMA.at(slot), shape = SHAPE.at(slot)](
                                                           crucible::CompiledScope& scope) noexcept {
                                            auto step = scope.advance(schema, shape);
                                            bench::do_not_optimize(step);
                                        })
                                         .is_some();
            bench::do_not_optimize(is_replayed);
            slot = next_in_cycle(slot);
        });
        ctx.deactivate();
        return r;
    }());

    bench::add_report(reports, [&] {
        constexpr uint32_t BIG = 32;
        using BigSlot = ::fixy::Index<BIG>;
        ::fixy::FixedArray<SchemaHash, BIG> big_sch{};
        ::fixy::FixedArray<ShapeHash, BIG> big_shp{};
        for (BigSlot const i : ::fixy::IndexRange<BIG>{}) {
            big_sch.set(i, SchemaHash{0x1000 + i.raw()});
            big_shp.set(i, ShapeHash{0x2000 + i.raw()});
        }
        BenchRegion br{big_sch.view(), big_shp.view()};
        crucible::test::LeaseRig leases{::foundation::effects::testing::test().alloc, br.region};
        CrucibleContext ctx{::foundation::effects::testing::test().alloc, leases.held};
        ctx.activate(leases.source()).expect("the host gives the pool of the bench region");

        // Each op opens one compiled scope, and the body sinks the step, as in
        // the row of 8 ops.
        BigSlot slot = ::fixy::index<0>();
        auto r = bench::run("CrucibleContext::advance (cyclic, 32 ops)", [&] {
            bench::do_not_optimize(ctx);
            const bool is_replayed = ctx.with_compiled([schema = big_sch.at(slot), shape = big_shp.at(slot)](
                                                           crucible::CompiledScope& scope) noexcept {
                                            auto step = scope.advance(schema, shape);
                                            bench::do_not_optimize(step);
                                        })
                                         .is_some();
            bench::do_not_optimize(is_replayed);
            slot = next_in_cycle(slot);
        });
        ctx.deactivate();
        return r;
    }());

    // ── record_op path ─────────────────────────────────────────────
    bench::print("\n--- record_op path ---\n");

    // Each record case runs RECORD_BODIES bodies.  The two record_op cases
    // count the refusals of record_op, and a refusal ends the bench, because
    // the case then timed a full ring and not the append that its name says.
    // Each body gives the op a schema hash that no other body gives, so the
    // detector finds no iteration and the Vigil stays in the RECORD mode.
    // The seal of a copy of the entry with the hash is the one cost that this
    // adds.
    bench::add_report(reports, with_boxed_vigil(pipeline_cores, [](Vigil& vigil) noexcept {
                          uint64_t refused = 0;
                          uint64_t tick = 0;
                          auto report = bench::Run("Vigil::record_op (0 metas, profiler hook)")
                                            .warmup(RECORD_WARMUP)
                                            .samples(RECORD_SAMPLES)
                                            .batch(RECORD_BATCH)
                                            .core(bench::env_core())
                                            .measure([&] {
                                                const TraceRing::SealedEntry entry =
                                                    seal_hook_entry(SchemaHash{0x1000000u + tick++});
                                                const bool took = vigil.record_op(certify_synthetic_op(entry));
                                                refused += static_cast<uint64_t>(!took);
                                                bench::do_not_optimize(took);
                                            });
                          CRUCIBLE_BENCH_CHECK(refused == 0);
                          return report;
                      }));

    bench::add_report(reports, with_boxed_vigil(pipeline_cores, [](Vigil& vigil) noexcept {
                          auto d = make_op(0, 1);
                          uint64_t refused = 0;
                          uint64_t tick = 0;
                          auto report = bench::Run("Vigil::record_op (2 metas)")
                                            .warmup(RECORD_WARMUP)
                                            .samples(RECORD_SAMPLES)
                                            .batch(RECORD_BATCH)
                                            .core(bench::env_core())
                                            .measure([&] {
                                                const TraceRing::SealedEntry entry =
                                                    seal_body_entry(SchemaHash{0x1000000u + tick++});
                                                const bool took =
                                                    vigil.record_op(certify_synthetic_op(entry, d.records));
                                                refused += static_cast<uint64_t>(!took);
                                                bench::do_not_optimize(took);
                                            });
                          CRUCIBLE_BENCH_CHECK(refused == 0);
                          return report;
                      }));

    // ── dispatch_op RECORDING ──────────────────────────────────────
    bench::print("\n--- dispatch_op RECORDING ---\n");

    // The answer of dispatch_op does not tell a refusal of the ring.  The run
    // stays below the room of the ring, so no body meets a full ring.  The
    // count of RECORD answers shows that the Vigil stayed in the RECORD mode.
    bench::add_report(reports, with_boxed_vigil(pipeline_cores, [](Vigil& vigil) noexcept {
                          auto d = make_op(0, 1);
                          uint64_t recorded = 0;
                          uint64_t tick = 0;
                          auto report = bench::Run("dispatch_op [RECORDING, no pending]")
                                            .warmup(RECORD_WARMUP)
                                            .samples(RECORD_SAMPLES)
                                            .batch(RECORD_BATCH)
                                            .core(bench::env_core())
                                            .measure([&] {
                                                const TraceRing::SealedEntry entry =
                                                    seal_body_entry(SchemaHash{0x1000000u + tick++});
                                                const auto r =
                                                    vigil.dispatch_op(certify_synthetic_op(entry, d.records));
                                                recorded += static_cast<uint64_t>(r.is_record());
                                                bench::do_not_optimize(r);
                                            });
                          CRUCIBLE_BENCH_CHECK(recorded == tick);
                          return report;
                      }));

    // The record door of a kernel (with_recorded_source of
    // crucible/ValidatedOp.h) as the vessel calls it: the dispatch builds the
    // entry in the slot of the ring, checks it against the ladder, and records
    // the op.  The two records are the slots
    // of a frame, as the slots of a Recording are.  Each body gives the op a
    // schema hash that no other body gives, so the Vigil stays in the RECORD
    // mode, and the run stays below the room of the ring.  One nest is open for
    // the run, so the time holds the dispatch and no open or close of a nest.
    bench::add_report(
        reports, with_boxed_vigil(pipeline_cores, [](Vigil& vigil) noexcept {
            ::foundation::core::WindowStack<TensorMeta, 2> slots{};
            uint64_t recorded = 0;
            uint64_t tick = 0;
            auto report = vigil.with_op_nest([&](crucible::VigilOpNest const& nest) {
                return bench::Run("dispatch_op [RECORDING, built by the record door]")
                    .warmup(RECORD_WARMUP)
                    .samples(RECORD_SAMPLES)
                    .batch(RECORD_BATCH)
                    .core(bench::env_core())
                    .measure([&] {
                        const SchemaHash schema{0x2000000u + tick++};
                        slots.template with_foreign_window<2>(
                            [&nest, &recorded, schema](auto run) noexcept {
                                crucible::with_recorded_source<2>(
                                    std::move(run), crucible::OpRecordCounts{.inputs = 1, .outputs = 1},
                                    [schema](TraceRing::Entry& built, ::fixy::View<const TensorMeta>) noexcept {
                                        built.schema_hash = schema;
                                        built.shape_hash = SHAPE.at(::fixy::index<1>());
                                    },
                                    [&nest, &recorded](auto const& source) noexcept {
                                        const auto r = Vigil::dispatch_built_op(nest, source);
                                        recorded += static_cast<uint64_t>(r.is_record());
                                        bench::do_not_optimize(r);
                                    });
                            },
                            []() noexcept { ::fixy::unreachable(); });
                    });
            });
            CRUCIBLE_BENCH_CHECK(recorded == tick);
            return report;
        }));

    // The C entry of crucible_mode.py: the checks of the arrays of the
    // caller, the fold of seven scalars, two of them past the five inline
    // slots, the decode of the two records and the dispatch.  Each body gives
    // the op a schema hash that no other body gives, so the Vigil stays in the
    // RECORD mode, and the run stays below the room of the ring.
    bench::add_report(reports, [&] {
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[bench-calls-entries]: the bench calls the C entries of the vessel with the arrays of a caller")
        CrucibleHandle handle = 0;
        // The Vigil of the handle starts its pipeline on the core of slot 1, as make_vigil does.
        CRUCIBLE_BENCH_CHECK(
            bench::run_on_cores(pipeline_cores, [&handle] { return crucible_create(0, &kEntryConfiguration, &handle); })
            == CRUCIBLE_HANDLE_LIVE);
        ::fixy::FixedArray<CrucibleMeta, 2> records{};
        for (::fixy::Index<2> position : ::fixy::FixedArray<CrucibleMeta, 2>::indices()) {
            CrucibleMeta record{};
            record.sizes[0] = 4;
            record.strides[0] = 1;
            record.ndim = 1;
            record.dtype = static_cast<int8_t>(ScalarType::Float);
            record.device_idx = -1;
            record.flags = 0x02;
            record.storage_nbytes = 16;
            record.data_ptr = std::bit_cast<void*>(uintptr_t{0x10000} * (position.raw() + 1));
            records.set(position, record);
        }
        // lr, beta1, beta2, weight_decay and eps of a fused Adam step as data
        // doubles, then amsgrad and maximize as structural bools.
        const ::fixy::FixedArray<int64_t, 7> values{std::bit_cast<int64_t>(0.001),
                                                    std::bit_cast<int64_t>(0.9),
                                                    std::bit_cast<int64_t>(0.999),
                                                    std::bit_cast<int64_t>(0.0),
                                                    std::bit_cast<int64_t>(1e-8),
                                                    0,
                                                    1};
        const ::fixy::FixedArray<uint8_t, 7> tags{1, 1, 1, 1, 1, 2, 2};
        const ::fixy::FixedArray<uint8_t, 7> roles{1, 1, 1, 1, 1, 0, 0};
        const CrucibleMeta* const metas = &records.at(::fixy::index<0>());
        const int64_t* const value_array = &values.at(::fixy::index<0>());
        const uint8_t* const tag_array = &tags.at(::fixy::index<0>());
        const uint8_t* const role_array = &roles.at(::fixy::index<0>());
        // The tensor list of the parameters and of the gradients, one tensor
        // each, whose lengths the guard word folds.
        const ::fixy::FixedArray<uint64_t, 2> lengths{1, 1};
        uint64_t recorded = 0;
        uint64_t tick = 0;
        // One argument block for the shape of the op, as crucible_mode.py keeps
        // it.  Each call writes a new schema hash, so each op records.
        CrucibleDispatchArgs block{.handle = handle,
                                   .schema_hash = 0,
                                   .metas = metas,
                                   .scalar_values = value_array,
                                   .scalar_tags = tag_array,
                                   .scalar_roles = role_array,
                                   .list_lengths = &lengths.at(::fixy::index<0>()),
                                   .n_metas = 2,
                                   .num_inputs = 1,
                                   .num_outputs = 1,
                                   .num_scalars = 7,
                                   .op_flags = crucible::OpFlags{}.with_grad_enabled().bits(),
                                   .n_lists = 2,
                                   .pad1 = 0};
        auto report = bench::Run("crucible_dispatch_op_ex [RECORDING, 2 records, 7 scalars, 2 lists]")
                          .warmup(RECORD_WARMUP)
                          .samples(RECORD_SAMPLES)
                          .batch(RECORD_BATCH)
                          .core(bench::env_core())
                          .measure([&] {
                              block.schema_hash = 0x1000000u + tick++;
                              const CrucibleDispatchResult r = crucible_dispatch_op_ex(&block);
                              recorded += static_cast<uint64_t>(r.action == CRUCIBLE_ACTION_RECORD);
                              bench::do_not_optimize(r);
                          });
        CRUCIBLE_BENCH_CHECK(recorded == tick);
        CRUCIBLE_BENCH_CHECK(crucible_destroy(handle) == CRUCIBLE_HANDLE_LIVE);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        return report;
    }());

    // ── dispatch_op COMPILED ───────────────────────────────────────
    bench::print("\n--- dispatch_op COMPILED ---\n");

    // Each COMPILED row holds its state in a home of the harness
    // (bench::RowHome).  The distance from its state to the frame of its
    // timed loop then depends only on the code of the row, and not on the
    // frame of main.
    bench::add_report(reports, [&] {
        auto home = bench::build_row_home(
            [&pipeline_cores]() noexcept {
                return CompiledAtSlot{CompiledVigil{InputSource::PreviousOutput, pipeline_cores}, ::fixy::index<0>()};
            },
            [](CompiledAtSlot& row) noexcept {
                const OpData& d = row.compiled.cycle.at(row.slot);
                auto r = row.compiled.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
                bench::do_not_optimize(r);
                row.slot = next_in_cycle(row.slot);
            });
        CRUCIBLE_BENCH_CHECK(home->state.compiled.unexpected_results == 0);
        return bench::run("dispatch_op [COMPILED, cyclic]", *home);
    }());

    bench::add_report(reports, [&] {
        auto home =
            bench::build_row_home([&pipeline_cores]() noexcept { return CompiledWithOutput{pipeline_cores}; },
                                  [](CompiledWithOutput& row) noexcept {
                                      const OpData& d = row.compiled.cycle.at(row.slot);
                                      auto r = row.compiled.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
                                      if (r.is_compiled())
                                          bench::do_not_optimize(row.compiled.vigil.resolve_slot_address(
                                              row.fg, crucible::OutputPosition{0}));
                                      bench::do_not_optimize(r);
                                      row.slot = next_in_cycle(row.slot);
                                  });
        CRUCIBLE_BENCH_CHECK(home->state.compiled.unexpected_results == 0);
        return bench::run("dispatch_op [COMPILED + output_ptr]", *home);
    }());

    // The position of the body runs over the ops before the last op.  At the
    // end of that run the body dispatches the last op too.
    bench::add_report(reports, [&] {
        auto home = bench::build_row_home(
            [&pipeline_cores]() noexcept {
                return CompiledAtLead{CompiledVigil{InputSource::PreviousOutput, pipeline_cores}, ::fixy::index<0>()};
            },
            [](CompiledAtLead& row) noexcept {
                const OpData& d = row.compiled.cycle.at(row.slot);
                auto r = row.compiled.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
                bench::do_not_optimize(r);
                ::fixy::Option<LeadSlot> next = LeadSlot::check(row.slot.raw() + 1);
                if (next.is_none()) {
                    const OpData& last = row.compiled.cycle.at(::fixy::index<NUM_OPS - 1>());
                    auto rl = row.compiled.vigil.dispatch_op(certify_synthetic_op(last.entry, last.records));
                    bench::do_not_optimize(rl);
                }
                row.slot = std::move(next).value_or(LeadSlot{::fixy::index<0>()});
            });
        CRUCIBLE_BENCH_CHECK(home->state.compiled.unexpected_results == 0);
        return bench::run("dispatch_op [COMPILED, MATCH only]", *home);
    }());

    bench::add_report(reports, [&] {
        auto home = bench::build_row_home(
            [&pipeline_cores]() noexcept { return CompiledVigil{InputSource::PreviousOutput, pipeline_cores}; },
            dispatch_cycle);
        CRUCIBLE_BENCH_CHECK(home->state.unexpected_results == 0);
        return bench::run("dispatch_op [full 8-op iteration]", *home);
    }());

    // The same cycle with data scalars, whose values the replay of an op binds.
    // One op of eight with a scalar is near to a training step, where about one
    // op of ten has one: the alpha of an add, or the value of a fill.  The other
    // seven ops then meet a cursor that waits for a later op.  In the last two
    // rows, each op has one scalar, or three.
    const auto add_bound_scalars = [&reports, &pipeline_cores](OpLoad load, std::size_t bound, ::fixy::TextView name) {
        bench::add_report(reports, [&] {
            auto home = bench::build_row_home(
                [&pipeline_cores, load]() noexcept { return CompiledVigil{load, pipeline_cores}; }, dispatch_cycle);
            CRUCIBLE_BENCH_CHECK(home->state.unexpected_results == 0);
            CRUCIBLE_BENCH_CHECK(count_bound_scalars(home->state.vigil) == bound);
            return bench::run(name, *home);
        }());
    };
    add_bound_scalars({::fixy::index<1>(), ScalarOps::One}, 1, "dispatch_op [8-op iteration, one op with a scalar]");
    add_bound_scalars({::fixy::index<1>(), ScalarOps::Each}, NUM_OPS, "dispatch_op [8-op iteration, a scalar each]");
    add_bound_scalars({::fixy::index<3>(), ScalarOps::Each}, NUM_OPS * 3,
                      "dispatch_op [8-op iteration, 3 scalars each]");

    // The same cycle with a tail for each op.  In a training step of ResNet-50, about four ops
    // of ten have one: each convolution and each batch norm, and their backward ops.
    const auto add_tailed = [&reports, &pipeline_cores](TailLoad tail, std::size_t bound, ::fixy::TextView name) {
        bench::add_report(reports, [&] {
            auto home = bench::build_row_home(
                [&pipeline_cores, tail]() noexcept { return CompiledWithTail{tail, pipeline_cores}; },
                dispatch_tailed_cycle);
            CRUCIBLE_BENCH_CHECK(home->state.compiled.unexpected_results == 0);
            CRUCIBLE_BENCH_CHECK(count_bound_scalars(home->state.compiled.vigil) == bound);
            bench::Report report = bench::run(name, *home);
            CRUCIBLE_BENCH_CHECK(home->state.compiled.vigil.diverged_count() == 0);
            return report;
        }());
    };
    add_tailed(TailLoad::Structural, 0, "dispatch_op [8-op iteration, a structural tail each]");
    add_tailed(TailLoad::WithData, NUM_OPS * 2, "dispatch_op [8-op iteration, a tail with 2 data scalars each]");

    // Each body dispatches the op after the matched position of the last
    // result, so each body waits for that position.  The row times the path
    // of the position from the guard to the result.
    bench::add_report(reports, [&] {
        auto home = bench::build_row_home(
            [&pipeline_cores]() noexcept {
                return CompiledAtSlot{CompiledVigil{InputSource::PreviousOutput, pipeline_cores}, ::fixy::index<0>()};
            },
            [](CompiledAtSlot& row) noexcept {
                const OpData& d = row.compiled.cycle.at(row.slot);
                const DispatchResult r = row.compiled.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
                const uint32_t matched =
                    r.match([](MatchedStep step) noexcept { return step.op_index().value().raw(); },
                            [] noexcept { return uint32_t{0}; });
                row.slot = OpSlot::check((matched + 1) % NUM_OPS).expect("the remainder is below NUM_OPS");
            });
        CRUCIBLE_BENCH_CHECK(home->state.compiled.unexpected_results == 0);
        return bench::run("dispatch_op [COMPILED, chained position]", *home);
    }());

    // The replay of a model binds the parameters of each op to the storage of
    // the live op.  In the two rows that follow, each op after the first one
    // reads one parameter, so the replay binds one external slot for it.  The
    // region has one external slot for each parameter.
    bench::add_report(reports, [&] {
        auto home = bench::build_row_home(
            [&pipeline_cores]() noexcept {
                return CompiledAtSlot{CompiledVigil{InputSource::Parameter, pipeline_cores}, ::fixy::index<0>()};
            },
            [](CompiledAtSlot& row) noexcept {
                const OpData& d = row.compiled.cycle.at(row.slot);
                auto r = row.compiled.vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
                bench::do_not_optimize(r);
                row.slot = next_in_cycle(row.slot);
            });
        CRUCIBLE_BENCH_CHECK(home->state.compiled.unexpected_results == 0);
        CRUCIBLE_BENCH_CHECK(count_external_slots(home->state.compiled.vigil) == NUM_OPS - 1);
        return bench::run("dispatch_op [COMPILED, external reads]", *home);
    }());

    bench::add_report(reports, [&] {
        auto home = bench::build_row_home(
            [&pipeline_cores]() noexcept { return CompiledVigil{InputSource::Parameter, pipeline_cores}; },
            dispatch_cycle);
        CRUCIBLE_BENCH_CHECK(home->state.unexpected_results == 0);
        CRUCIBLE_BENCH_CHECK(count_external_slots(home->state.vigil) == NUM_OPS - 1);
        return bench::run("dispatch_op [8-op iteration, external reads]", *home);
    }());

    // The same cycle with new blocks in each iteration, for a Vigil that follows the front end
    // and for one that computes, which compares the storage of each tensor.  The difference of
    // the two rows is the price of 15 compared tensors.
    const auto add_new_blocks = [&reports, &pipeline_cores](ReplayUse use, ::fixy::TextView name) {
        bench::add_report(reports, [&] {
            auto home = bench::build_row_home(
                [&pipeline_cores, use]() noexcept { return CompiledWithNewBlocks{use, pipeline_cores}; },
                dispatch_new_blocks);
            CRUCIBLE_BENCH_CHECK(home->state.unexpected_results == 0);
            bench::Report report = bench::run(name, *home);
            CRUCIBLE_BENCH_CHECK(home->state.vigil.diverged_count() == 0 && home->state.vigil.is_compiled());
            return report;
        }());
    };
    add_new_blocks(ReplayUse::follow, "dispatch_op [8-op iteration, new blocks]");
    add_new_blocks(ReplayUse::compute, "dispatch_op [8-op iteration, new blocks, computing]");

    bench::add_report(reports, report_first_replay(pipeline_cores, "first replay of 1000 ops [external reads]", 1000));
    bench::add_report(reports, report_first_replay(pipeline_cores, "first replay of 5000 ops [external reads]", 5000));
    bench::add_report(reports,
                      report_first_replay(pipeline_cores, "first replay of 20000 ops [external reads]", 20000));

    // Each op reads an external slot of its own.  The rows at two sizes show that the
    // replay of an op whose slot takes another storage does not grow with the slots.
    bench::add_report(reports, report_wide_replay(pipeline_cores, "replay of 1000 ops [external storages stay]", 1000,
                                                  WideStorages::Stay));
    bench::add_report(reports, report_wide_replay(pipeline_cores, "replay of 1000 ops [external storages change]", 1000,
                                                  WideStorages::Change));
    bench::add_report(reports, report_wide_replay(pipeline_cores, "replay of 20000 ops [external storages stay]", 20000,
                                                  WideStorages::Stay));
    bench::add_report(reports, report_wide_replay(pipeline_cores, "replay of 20000 ops [external storages change]",
                                                  20000, WideStorages::Change));

    // ── Cold path ──────────────────────────────────────────────────
    bench::print("\n--- cold paths ---\n");

    // Divergence is single-shot per sample: each call destroys compiled
    // state. The harness auto-batch won't help; a fresh compiled Vigil
    // is built inside the body every sample. The Report thus measures
    // *end-to-end* cost (setup + advance + divergence), not divergence
    // alone — label makes that explicit.
    //
    // The body counts the results that are not the expected ones, and the
    // check after the measurement reads the count, so no check runs in the
    // timed body.
    bench::add_report(reports, [&] {
        bench::Run r{"divergence [end-to-end: setup + dispatch]"};
        for (::fixy::CpuIndex const core : bench::env_core())
            (void)r.core(core);
        uint32_t unexpected_results = 0;
        auto report = r.samples(100).warmup(2).batch(1).measure([&] {
            unexpected_results += with_boxed_vigil<uint32_t>(pipeline_cores, [](Vigil& vigil) noexcept {
                uint32_t unexpected = setup_compiled_vigil(vigil);
                for (uint32_t i = 0; i < 3; i++) {
                    auto d = make_op(10, i);
                    const auto rr = vigil.dispatch_op(certify_synthetic_op(d.entry, d.records));
                    unexpected += static_cast<uint32_t>(rr.is_record());
                }
                const TraceRing::SealedEntry bad{::fixy::build_sealed, []() noexcept {
                                                     TraceRing::Entry built{};
                                                     built.schema_hash = SchemaHash{0xBAD};
                                                     built.shape_hash = SHAPE.at(::fixy::index<3>());
                                                     built.num_inputs = 1;
                                                     built.num_outputs = 1;
                                                     return built;
                                                 }};
                ::fixy::FixedList<TensorMeta, 2> bad_list{};
                (void)bad_list.append(make_meta(fake_address(IterationNumber{10}, OpPosition{2})))
                    .expect("the list holds the two records of an op");
                (void)bad_list.append(make_meta(fake_address(IterationNumber{10}, OpPosition{3})))
                    .expect("the list holds the two records of an op");
                const SealedRecords<2> bad_metas{std::move(bad_list)};
                auto rr = vigil.dispatch_op(certify_synthetic_op(bad, bad_metas));
                bench::do_not_optimize(rr);
                unexpected += static_cast<uint32_t>(rr.is_compiled());
                unexpected += static_cast<uint32_t>(rr.status() != ReplayStatus::DIVERGED);
                return unexpected;
            });
        });
        CRUCIBLE_BENCH_CHECK(unexpected_results == 0);
        return report;
    }());

    bench::add_report(reports, [&] {
        auto test = ::foundation::effects::testing::test();
        ::fixy::BumpArena<DagArena> arena =
            ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16});
        constexpr uint32_t NR = 4;
        ::fixy::FixedList<DagRef<RegionNode>, NR> regions{};
        for (uint32_t r = 0; r < NR; r++) {
            // One frame on the arena builds the ops, the region and its plan.
            const DagRef<RegionNode> region =
                ::foundation::core::with_arena_frame(arena, [alloc = test.alloc, r](auto& frame) noexcept {
                    auto ops_run = make_op_run(alloc, frame, NUM_OPS);
                    // A plain View of an arena run: the View carries no brand of its arena.
                    const ::fixy::View<TraceEntry> ops = ops_run.view();
                    for (OpSlot const i : ::fixy::IndexRange<NUM_OPS>{}) {
                        TraceEntry& op = *ops.get(i.raw()).expect("i is below NUM_OPS");
                        op.schema_hash = SCHEMA.at(i);
                        op.shape_hash = ShapeHash{SHAPE.at(i).raw() + r * 0x100};
                    }
                    auto const made = make_region(alloc, frame, ops_run);
                    // A plan of no slot: a new plan holds the empty run.
                    auto const plan = frame.template make<MemoryPlan>(alloc);
                    plan->pool_bytes = 0;
                    check_single_cpu_plan(*plan);
                    frame.store(made, &RegionNode::plan, plan);
                    return made.weaken();
                });
            static_cast<void>(regions.append(region).expect("the list holds NR regions"));
        }
        // The table of leases of the cache.  Each region takes the word of a
        // slot of its own, with the first live generation.
        HeldRegions held{::foundation::effects::testing::test().alloc};
        RegionCache cache;
        uint64_t slot = 0;
        for (DagRef<RegionNode> const region : regions) {
            cache.insert(held, HeldRegions::Origin{BackgroundThread::RegionWord{(uint64_t{1} << 32) | slot}}, region);
            ++slot;
        }

        SchemaHash tgt_schema = SCHEMA.at(::fixy::index<3>());
        ShapeHash tgt_shape{SHAPE.at(::fixy::index<3>()).raw() + 2 * 0x100};
        RegionNode const& first_region = **regions.get(0).expect("the list holds the first region");
        const crucible::ConstRegionLink excluded = crucible::ConstRegionLink::some(::fixy::to(first_region));
        return bench::run("RegionCache::find_alternate (4 entries)", [&] {
            auto found = cache.find_alternate(held, 3, tgt_schema, tgt_shape, excluded);
            bench::do_not_optimize(found);
        });
    }());

    // ── The life of a Vigil ────────────────────────────────────────
    //
    // The create builds a Vigil in a Box, as crucible_create does: it makes
    // its trace ring and its metadata log, and starts the background
    // pipeline.  The destroy stops the pipeline and gives back the memory of
    // the two rings.  The create row keeps each Vigil that it makes, and the
    // destroy row ends them, one in each sample.  So each row times one of
    // the two halves alone.  The create runs on the cores of the pipeline,
    // as make_vigil does, so the threads of each Vigil start off the
    // measuring core, and the destroy row joins them there.  The time of the
    // create holds the move of the measuring thread to these cores and back.
    //
    // The row creates its Vigils back to back, so each create runs beside
    // the lead populate of the Vigil made just before it.  At its start, the
    // consumer of a metadata log makes its next two segments resident: 5014
    // pages faulted in the 300 ms after a create, off the creating thread.  That
    // populate shares the cores and the address space with the next create.
    // On 3 claimed cores of the bench host, a create back to back took
    // 27.7 ms at p50, and a create 300 ms after the last one took 14.3 ms.
    // The row times the back-to-back case by design.
    {
        constexpr size_t kVigilSamples = 16;
        constexpr size_t kVigilWarmup = 2;
        ::fixy::FixedList<::fixy::Box<Vigil>, kVigilSamples + kVigilWarmup> made{};
        bench::add_report(reports, [&made, &pipeline_cores] {
            return bench::Run("Vigil create (in a Box)")
                .samples(kVigilSamples)
                .warmup(kVigilWarmup)
                .batch(1)
                .fan_out()
                .measure([&made, &pipeline_cores] {
                    ::fixy::Box<Vigil> vigil = bench::run_on_cores(pipeline_cores, [] {
                        return ::fixy::mint_box_built<Vigil>(
                            ::foundation::effects::testing::test().alloc, []() noexcept {
                                return crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()},
                                                            Vigil::Config{});
                            });
                    });
                    static_cast<void>(made.append(std::move(vigil)).expect("the list holds each Vigil of the row"));
                });
        }());
        bench::add_report(reports, [&made] {
            return bench::Run("Vigil destroy (of a Box)")
                .samples(kVigilSamples)
                .warmup(kVigilWarmup)
                .batch(1)
                .fan_out()
                .measure([&made] {
                    ::fixy::Option<::fixy::Box<Vigil>> ended = made.take_last();
                    bench::do_not_optimize(ended);
                });
        }());
    }

    bench::emit_reports_text(reports.view());

    // ── compare: dispatch_op RECORDING vs record_op (overhead) ─────
    //
    // dispatch_op [RECORDING] does everything record_op does, plus:
    //   - ctx_.is_compiled() check (false)
    //   - pending_region_.load(acquire) + pending_activation_ branch
    //   - return DispatchResult instead of bool
    // The Δ is the dispatch wrapper's overhead on the RECORDING path.
    const size_t ri_rec = 8;  // Vigil::record_op (2 metas)
    const size_t ri_dis = 9;  // dispatch_op [RECORDING, no pending]
    bench::print("\n=== compare — dispatch_op vs record_op (RECORDING) ===\n  ");
    bench::compare(*reports.get(ri_rec).expect("the row of Vigil::record_op"),
                   *reports.get(ri_dis).expect("the row of dispatch_op in RECORDING mode"))
        .print_text();

    // COMPILED cyclic vs full-iteration (per-op amortized):
    // the full-iteration Report divides its total by 8 (roughly).
    bench::print("\n=== compare — COMPILED cyclic vs full-iteration ===\n  ");
    const size_t ri_cyclic = 12;  // dispatch_op [COMPILED, cyclic]
    const size_t ri_iteration = 15;  // dispatch_op [full 8-op iteration]
    bench::compare(*reports.get(ri_cyclic).expect("the row of the COMPILED cyclic dispatch"),
                   *reports.get(ri_iteration).expect("the row of the full iteration"))
        .print_text();

    bench::emit_reports_json(reports.view(), json);
    return 0;
}
