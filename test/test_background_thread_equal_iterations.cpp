// An iteration that is equal to the last built one gets no build (crucible/RegionBase.h).
//
// Each test records some iterations of one small program.  The ops of the iterations have one guard
// word at each place, so the detector cuts each iteration.  Between two iterations the program
// changes something: the addresses of its storages, a field of a record, a fact of an op, or the
// tensor that an op reads.
//
// The oracle needs no knowledge of the compare.  The test builds each iteration alone, with the
// trace build and the packing of a thread that runs no pipeline.  The region that the pipeline
// publishes for an iteration must be that region: each op, each record, each source, each slot
// with its offset, and the content hash.  Only the facts that a region of equal iterations can
// have from an earlier one stay out: the address, the generation and the version of a record, and
// the value of a data scalar.  So a compare that calls two different iterations equal is red here.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/RegionBase.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Time.h>
#include <foundation/core/FieldPairs.h>
#include <foundation/effects/Effect.h>

#include "foundation/philox_stream.h"
#include "test_harness.h"
#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using crucible::BackgroundThread;
using crucible::BuiltRegion;
using crucible::MetaIndex;
using crucible::OpIndex;
using crucible::ScalarRole;
using crucible::ScalarSlot;
using crucible::ScalarType2;
using crucible::TailRole;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::test::PhiloxStream;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

void pause_a_moment() noexcept { static_cast<void>(::fixy::time::mint_bounded_sleep<100000>(kTest).sleep_for(100000)); }

// The program: twelve ops, and ten storages.
constexpr std::uint32_t kOps = 12;
constexpr std::uint32_t kStorages = 10;
constexpr std::uint32_t kMostRecords = 4;
// The op with two inline scalars and no tensor, and the op with a tail.
constexpr std::uint32_t kScalarOp = 5;
constexpr std::uint32_t kTailOp = 7;

// The facts of a storage that change from one iteration to the next one.
struct Storage {
    std::uint64_t base = 0;
    crucible::StorageGeneration generation{};
};

// A tensor of an op: a view of a storage, or a tensor with no address.
struct Tensor {
    std::uint32_t storage = 0;
    std::uint32_t view = 0;
    bool is_empty = false;
};

struct OpRow {
    TraceRing::Entry entry{};
    ::fixy::FixedArray<TensorMeta, kMostRecords> records{};
    crucible::ScalarTail tail{};
    crucible::ScopeHash scope{};
    crucible::CallsiteHash callsite{};
    crucible::OpDepth depth{};

    [[nodiscard]] std::uint32_t record_count() const noexcept {
        return std::uint32_t{entry.num_inputs} + std::uint32_t{entry.num_outputs};
    }
};
using Iteration = ::fixy::FixedArray<OpRow, kOps>;

// The facts of a program.  build() gives the rows of an iteration of it.
struct Program {
    ::fixy::FixedArray<Storage, kStorages> storages{};
    ::fixy::FixedArray<::fixy::FixedArray<Tensor, kMostRecords>, kOps> tensors{};

    [[nodiscard]] static ::fixy::Index<kOps> op_at(std::uint32_t op) noexcept {
        return ::fixy::Index<kOps>::check(op).expect("an op of the program");
    }
};

[[nodiscard]] ::fixy::Index<kMostRecords> record_at(std::uint32_t record) noexcept {
    return ::fixy::Index<kMostRecords>::check(record).expect("a record of an op");
}
[[nodiscard]] ::fixy::Index<kStorages> storage_at(std::uint32_t storage) noexcept {
    return ::fixy::Index<kStorages>::check(storage).expect("a storage of the program");
}

[[nodiscard]] TensorMeta meta_of(Program const& program, Tensor tensor) noexcept {
    Storage const storage = program.storages.at(storage_at(tensor.storage));
    TensorMeta meta{};
    ::fixy::FixedArray<crucible::TensorDim, 2> const dims{crucible::tensor_dim(4), crucible::tensor_dim(8)};
    meta.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{dims.view()}).expect("a shape of rank 2"));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.storage_offset = std::int64_t{tensor.view} * 4;
    meta.storage_nbytes = 4096;
    meta.storage_generation = storage.generation;
    if (!tensor.is_empty)
        meta.data_ptr = crucible::mint_synthetic_data_ptr(
            crucible::SyntheticAddress{storage.base + std::uint64_t{tensor.view} * 16});
    return meta;
}

// The inputs of each op.  The op after the first ones reads up to three tensors.
[[nodiscard]] constexpr std::uint16_t inputs_of(std::uint32_t op) noexcept {
    return op == kScalarOp ? std::uint16_t{0} : static_cast<std::uint16_t>(op % 4);
}

[[nodiscard]] Iteration build(Program const& program) noexcept {
    Iteration iteration{};
    for (std::uint32_t op = 0; op < kOps; ++op) {
        OpRow row{};
        row.entry.schema_hash = crucible::SchemaHash{0x4000 + op};
        row.entry.shape_hash = crucible::ShapeHash{0x5000 + op};
        row.entry.num_inputs = inputs_of(op);
        row.entry.num_outputs = op == kScalarOp ? std::uint16_t{0} : std::uint16_t{1};
        for (std::uint32_t record = 0; record < row.record_count(); ++record)
            row.records.set(record_at(record),
                            meta_of(program, program.tensors.at(Program::op_at(op)).at(record_at(record))));
        if (op == kScalarOp) {
            row.entry.num_scalar_args = 2;
            row.entry.scalar_values.set(::fixy::index<0>(), 11);
            row.entry.scalar_values.set(::fixy::index<1>(), 22);
            row.entry.set_data_slots(crucible::DataSlots{}.with(ScalarSlot{::fixy::index<0>()}, ScalarRole::DATA));
        }
        if (op == kTailOp) {
            CRUCIBLE_FATAL_INVARIANT(row.tail.try_append(33, 5, ScalarType2::INT));
            CRUCIBLE_FATAL_INVARIANT(row.tail.try_append_slot(crucible::ScalarTailSlot{
                .value = 44, .position = 6, .tag = ScalarType2::INT, .role = TailRole::STRUCTURAL}));
            CRUCIBLE_FATAL_INVARIANT(row.tail.try_append_slot(crucible::ScalarTailSlot{
                .value = 2, .position = 0, .tag = ScalarType2::INT, .role = TailRole::LENGTH}));
        }
        iteration.set(Program::op_at(op), row);
    }
    return iteration;
}

// Moves each storage to a new address with a new generation.
void move_storages(Program& program, std::uint32_t turn) noexcept {
    for (std::uint32_t storage = 0; storage < kStorages; ++storage)
        program.storages.set(storage_at(storage),
                             Storage{.base = (std::uint64_t{turn} * kStorages + storage + 1) << 20,
                                     .generation = crucible::StorageGeneration::known(
                                         crucible::AllocationCount{turn * kStorages + storage + 1})});
}

[[nodiscard]] std::uint32_t draw_below(PhiloxStream& draws, std::uint32_t bound) noexcept {
    return ::fixy::narrow<std::uint32_t>(draws.below(bound)).expect("a draw is below its bound");
}

// A program whose ops read and write some of the storages.
[[nodiscard]] Program make_program(PhiloxStream& draws) noexcept {
    Program program{};
    move_storages(program, 0);
    for (std::uint32_t op = 0; op < kOps; ++op) {
        ::fixy::FixedArray<Tensor, kMostRecords> tensors{};
        for (std::uint32_t record = 0; record < kMostRecords; ++record)
            tensors.set(record_at(record),
                        Tensor{.storage = draw_below(draws, kStorages), .view = draw_below(draws, 3)});
        program.tensors.set(Program::op_at(op), tensors);
    }
    return program;
}

// One thing that differs in an iteration.  Each value up to last_of_a_record changes one record.
enum class Change : std::uint8_t {
    // These change nothing that a region keeps, so the iteration stays equal.
    none = 0,
    version,
    data_scalar,
    data_scalar_of_the_tail,
    // These change a record.
    size,
    stride,
    dtype,
    device_type,
    device_index,
    layout,
    requires_grad,
    flags,
    output_number,
    storage_offset,
    storage_bytes,
    grad_fn,
    missing_address,
    unknown_generation,
    // These change an op.
    scope,
    callsite,
    depth,
    grad_mode,
    inference_mode,
    scalar,
    scalar_tag,
    data_slot,
    scalar_of_the_tail,
    position_in_the_tail,
    tag_in_the_tail,
    length_in_the_tail,
    shorter_tail,
    no_tail,
};
constexpr std::uint32_t kFirstOfRecords = static_cast<std::uint32_t>(Change::size);
constexpr std::uint32_t kFirstOfOps = static_cast<std::uint32_t>(Change::scope);
constexpr std::uint32_t kChanges = static_cast<std::uint32_t>(Change::no_tail) + 1;

[[nodiscard]] Change change_of(std::uint32_t number) noexcept {
    return ::fixy::enum_from<Change>(::fixy::narrow<std::uint8_t>(number).expect("a small number")).expect("a change");
}

void change_record(TensorMeta& meta, Change change) noexcept {
    ::fixy::FixedArray<crucible::TensorDim, 2> const other_sizes{crucible::tensor_dim(4), crucible::tensor_dim(7)};
    ::fixy::FixedArray<crucible::TensorDim, 2> const sizes{crucible::tensor_dim(4), crucible::tensor_dim(8)};
    ::fixy::FixedArray<crucible::TensorDim, 2> const strides{crucible::tensor_dim(8), crucible::tensor_dim(1)};
    ::fixy::FixedArray<crucible::TensorDim, 2> const other_strides{crucible::tensor_dim(9), crucible::tensor_dim(1)};
    auto const set_shape = [&meta](auto const& lanes, auto const& steps) noexcept {
        meta.set_shape(
            crucible::mint_tensor_shape(crucible::TensorSizes{lanes.view()}, crucible::TensorStrides{steps.view()})
                .expect("a shape of rank 2"));
    };
    if (change == Change::version) meta.version += 1;
    if (change == Change::size) set_shape(other_sizes, strides);
    if (change == Change::stride) set_shape(sizes, other_strides);
    if (change == Change::dtype) meta.dtype = crucible::ScalarType::Int;
    if (change == Change::device_type) meta.device_type = crucible::DeviceType::CUDA;
    if (change == Change::device_index) meta.device_idx = 3;
    if (change == Change::layout) meta.layout = crucible::Layout::Sparse;
    if (change == Change::requires_grad) meta.requires_grad = !meta.requires_grad;
    if (change == Change::flags)
        meta.set_flags(static_cast<std::uint8_t>(meta.flags.bits() ^ crucible::meta_flags::HAS_GRAD_FN));
    if (change == Change::output_number) meta.output_nr = 1;
    // The address stays, so the first byte of the storage moves too.
    if (change == Change::storage_offset) meta.storage_offset += 4;
    if (change == Change::storage_bytes) meta.storage_nbytes += 64;
    if (change == Change::grad_fn)
        meta.grad_fn_hash = crucible::grad_fn_hash(crucible::raw_grad_fn_hash(meta.grad_fn_hash) + 1);
    if (change == Change::missing_address) meta.data_ptr = {};
    if (change == Change::unknown_generation)
        meta.storage_generation = crucible::StorageGeneration::unknown(crucible::AllocatorEpoch{3});
}

// The tail of the op, with one of its slots changed or left out.
void change_tail(OpRow& row, Change change) noexcept {
    crucible::ScalarTail changed{};
    for (std::uint32_t position = 0; position < row.tail.size(); ++position) {
        crucible::ScalarTailSlot slot =
            row.tail.slot(crucible::TailIndex::check(position).expect("a slot of the tail"));
        if (change == Change::data_scalar_of_the_tail && slot.role == TailRole::DATA) slot.value += 1;
        if (change == Change::scalar_of_the_tail && slot.role == TailRole::STRUCTURAL) slot.value += 1;
        if (change == Change::length_in_the_tail && slot.role == TailRole::LENGTH) slot.value += 1;
        if (change == Change::position_in_the_tail && position == 0) slot.position = 4;
        if (change == Change::tag_in_the_tail && position == 0) slot.tag = ScalarType2::FLOAT;
        if (change == Change::shorter_tail && position + 1 == row.tail.size()) continue;
        CRUCIBLE_FATAL_INVARIANT(changed.try_append_slot(slot));
    }
    row.tail = change == Change::no_tail ? crucible::ScalarTail{} : changed;
}

void change_op(OpRow& row, Change change) noexcept {
    if (change == Change::scope) row.scope = crucible::ScopeHash{row.scope.raw() + 1};
    if (change == Change::callsite) row.callsite = crucible::CallsiteHash{row.callsite.raw() + 1};
    if (change == Change::depth) row.depth = crucible::OpDepth{2};
    if (change == Change::grad_mode) row.entry.op_flags = row.entry.op_flags.with_grad_enabled();
    if (change == Change::inference_mode) row.entry.op_flags = row.entry.op_flags.with_inference_mode();
}

void change_scalars(OpRow& row, Change change) noexcept {
    auto const add_one = [&row](auto slot) noexcept {
        row.entry.scalar_values.set(slot, row.entry.scalar_values.at(slot) + 1);
    };
    if (change == Change::data_scalar) add_one(::fixy::index<0>());
    if (change == Change::scalar) add_one(::fixy::index<1>());
    if (change == Change::scalar_tag) row.entry.set_scalar_type(1, ScalarType2::FLOAT);
    if (change == Change::data_slot)
        row.entry.set_data_slots(crucible::DataSlots{}.with(ScalarSlot{::fixy::index<1>()}, ScalarRole::DATA));
}

// Puts one change into an iteration, at an op and a record that have the fact.
void apply(Iteration& iteration, Change change, std::uint32_t op_draw, std::uint32_t record_draw) noexcept {
    if (change == Change::none) return;
    bool const is_of_a_record =
        change == Change::version
        || (static_cast<std::uint32_t>(change) >= kFirstOfRecords && static_cast<std::uint32_t>(change) < kFirstOfOps);
    bool const is_of_scalars = change == Change::data_scalar || change == Change::scalar || change == Change::scalar_tag
                            || change == Change::data_slot;
    bool const is_of_a_tail = change == Change::data_scalar_of_the_tail || change >= Change::scalar_of_the_tail;
    std::uint32_t op = op_draw % kOps;
    if (is_of_a_record && op == kScalarOp) ++op;
    if (is_of_scalars) op = kScalarOp;
    if (is_of_a_tail) op = kTailOp;
    OpRow row = iteration.at(Program::op_at(op));
    if (is_of_a_record) {
        ::fixy::Index<kMostRecords> const place = record_at(record_draw % row.record_count());
        TensorMeta meta = row.records.at(place);
        change_record(meta, change);
        row.records.set(place, meta);
    } else if (is_of_scalars) {
        change_scalars(row, change);
    } else if (is_of_a_tail) {
        change_tail(row, change);
    } else {
        change_op(row, change);
    }
    iteration.set(Program::op_at(op), row);
}

// The most iterations of a stream, and what the publish stage gave for each of them.
constexpr std::uint32_t kMostIterations = 400;

struct ExpectedRecord {
    using left_out =
        ::foundation::core::LeftOut<^^TensorMeta::data_ptr, ^^TensorMeta::storage_generation, ^^TensorMeta::version>;
};

void require_equal_records(::fixy::View<TensorMeta const> published, ::fixy::View<TensorMeta const> built) {
    CRUCIBLE_TEST_ASSERT(kTest, published.size() == built.size());
    for (auto const [left, right] : published.walk().try_zip(built.walk()).expect("two runs of one size")) {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::equal_fields<ExpectedRecord>(*left, *right)
                                        && "a published record has a field of another iteration");
        CRUCIBLE_TEST_ASSERT(kTest, left->data_ptr.is_none() == right->data_ptr.is_none());
        CRUCIBLE_TEST_ASSERT(kTest, left->storage_generation.is_known() == right->storage_generation.is_known());
    }
}

template <class Element>
void require_equal_runs(::fixy::View<Element const> published, ::fixy::View<Element const> built) {
    CRUCIBLE_TEST_ASSERT(kTest, published.size() == built.size());
    for (auto const [left, right] : published.walk().try_zip(built.walk()).expect("two runs of one size"))
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(*left, *right) && "a published region has another wiring");
}

void require_equal_ops(crucible::TraceEntry const& published, crucible::TraceEntry const& built) {
    CRUCIBLE_TEST_ASSERT(
        kTest, published.schema_hash == built.schema_hash && published.shape_hash == built.shape_hash
                   && published.scope_hash == built.scope_hash && published.callsite_hash == built.callsite_hash
                   && published.grad_enabled == built.grad_enabled && published.flags == built.flags
                   && published.kernel_id == built.kernel_id && published.depth == built.depth
                   && published.scalar_kinds == built.scalar_kinds && "a published op has a fact of another iteration");
    require_equal_records(published.input_metas(), built.input_metas());
    require_equal_records(published.output_metas(), built.output_metas());
    require_equal_runs(published.input_sources(), built.input_sources());
    require_equal_runs(published.output_sources(), built.output_sources());
    require_equal_runs(published.input_slot_ids(), built.input_slot_ids());
    require_equal_runs(published.output_slot_ids(), built.output_slot_ids());
    CRUCIBLE_TEST_ASSERT(kTest, published.num_scalar_args() == built.num_scalar_args());
    std::uint32_t data_left = built.scalar_kinds.data_slots().bits();
    for (auto const [left, right] :
         published.scalar_args().walk().try_zip(built.scalar_args().walk()).expect("equal")) {
        CRUCIBLE_TEST_ASSERT(kTest, (data_left & 1u) != 0 || *left == *right);
        data_left >>= 1;
    }
    CRUCIBLE_TEST_ASSERT(kTest, published.num_tail_scalars() == built.num_tail_scalars());
    for (auto const [left, right] :
         published.scalar_tail().walk().try_zip(built.scalar_tail().walk()).expect("equal")) {
        CRUCIBLE_TEST_ASSERT(kTest, left->position == right->position && left->tag == right->tag
                                        && left->role == right->role
                                        && (left->role == TailRole::DATA || left->value == right->value));
    }
}

// The region of each iteration of a stream, which the test built alone, and what the publish
// stage gave.  The publish stage is the one writer while the pipeline runs.
class Ledger final {
public:
    Ledger() noexcept = default;
    Ledger(Ledger const&) = delete("the callback of one thread names one ledger");
    Ledger& operator=(Ledger const&) = delete("the callback of one thread names one ledger");

    void expect(std::uint32_t iteration, BuiltRegion region) noexcept {
        built_.with_element(
            iteration,
            [&region](::fixy::Option<BuiltRegion>& place) noexcept {
                place = ::fixy::Option<BuiltRegion>::some(std::move(region));
            },
            [] noexcept { ::fixy::fatal("a stream has at most kMostIterations iterations"); });
    }

    // The first publication is the one of iteration 1: a period needs two iterations.
    void on_region_ready(crucible::MakeRegionCtx const& /*ctx*/, BackgroundThread::PublishStage const& /*stage*/,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        std::uint32_t const iteration = publications + 1;
        CRUCIBLE_TEST_ASSERT(kTest, iteration < kMostIterations);
        CRUCIBLE_TEST_ASSERT(kTest, ready.stored->key == ready.key);
        crucible::DagRef<crucible::RegionNode const> const region = ready.region;
        built_.with_element(
            iteration,
            [region](::fixy::Option<BuiltRegion>& place) noexcept {
                place.match(
                    [region](BuiltRegion const& own) noexcept { require_region(*region, own); },
                    [] noexcept { ::fixy::fatal("the pipeline published an iteration that the test did not build"); });
            },
            [] noexcept { ::fixy::fatal("a stream has at most kMostIterations iterations"); });
        bool const is_repeated =
            last_key_.is_some_and([&ready](BackgroundThread::RegionKey last) noexcept { return last == ready.key; });
        is_repeated_.set(::fixy::Index<kMostIterations>::check(iteration).expect("tested above"), is_repeated);
        last_key_ = ::fixy::some(ready.key);
        ++publications;
    }

    // True when the publication of the iteration gave the region of the one before.
    [[nodiscard]] bool is_repeated(std::uint32_t iteration) const noexcept {
        return is_repeated_.at(::fixy::Index<kMostIterations>::check(iteration).expect("an iteration of the stream"));
    }

    std::uint32_t publications = 0;

private:
    static void require_region(crucible::RegionNode const& published, BuiltRegion const& own) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, published.content_hash == own.content_hash()
                                        && "a published region has the name of another iteration");
        CRUCIBLE_TEST_ASSERT(kTest, published.num_ops() == own.ops().size());
        for (auto const [left, right] :
             published.ops.view().walk().try_zip(own.ops().walk()).expect("two regions of one size"))
            require_equal_ops(*left, *right);
        published.plan.option().match(
            [&own](crucible::DagRef<crucible::MemoryPlan const> plan) noexcept {
                require_equal_runs(plan->slots.view(), own.slots());
            },
            [&own] noexcept { CRUCIBLE_TEST_ASSERT(kTest, own.slots().size() == 0); });
    }

    struct BuiltBrand final {};
    ::foundation::core::Keyed<::foundation::core::HeapArray<::fixy::Option<BuiltRegion>>, BuiltBrand> built_{
        ::fixy::mint_heap_array_with<::fixy::Option<BuiltRegion>>(
            eff::testing::test().alloc, ::fixy::HeapCount<::fixy::Option<BuiltRegion>>::constant<kMostIterations>(),
            [](std::size_t) noexcept { return ::fixy::Option<BuiltRegion>{::fixy::none}; })};
    ::fixy::FixedArray<bool, kMostIterations> is_repeated_{};
    ::fixy::Option<BackgroundThread::RegionKey> last_key_{};
};

// Builds one iteration alone and packs its slots.
template <class Stopped>
[[nodiscard]] crucible::PlannedRegion plan_alone(crucible::test::RigLog& log, Stopped& stopped,
                                                 crucible::TraceScratch& scratch, Iteration const& iteration) {
    ::fixy::FixedColumns<kOps, TraceRing::Entry, MetaIndex, crucible::ScopeHash, crucible::CallsiteHash,
                         crucible::OpDepth, crucible::OpTail>
        columns{};
    ::fixy::FixedArray<crucible::ScalarTail, 1> tails{};
    bool has_tail = false;
    for (OpRow const& row : iteration) {
        MetaIndex start = MetaIndex::none();
        if (row.record_count() != 0) {
            start = log.append_metas(crucible::test::records_of(row.records, row.record_count()));
            CRUCIBLE_FATAL_INVARIANT(start.is_valid());
        }
        crucible::OpTail tail{};
        if (!row.tail.empty()) {
            CRUCIBLE_FATAL_INVARIANT(!has_tail);
            has_tail = true;
            tails.set(::fixy::index<0>(), row.tail);
            tail = crucible::OpTail::at(0);
        }
        CRUCIBLE_FATAL_INVARIANT(columns.append(row.entry, start, row.scope, row.callsite, row.depth, tail).is_ok());
    }
    ::fixy::Option<BuiltRegion::Parts> built{};
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    stopped.with_trace_build_state([&](BackgroundThread::TraceBuildState& state) noexcept {
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&](crucible::TraceScratch::Epoch& epoch, crucible::TraceGraphSlot graph_slot) noexcept {
                built = ::fixy::Option<BuiltRegion::Parts>::some(
                    BackgroundThread::build_trace_from(state, log.view(), eff::testing::test().alloc, epoch,
                                                       std::move(graph_slot), columns.view(),
                                                       tails.view().prefix_up_to(has_tail ? 1 : 0), numerics)
                        .expect("the build takes the iteration")
                        .region);
            });
    });
    return crucible::PlannedRegion::pack(eff::testing::test().alloc,
                                         std::move(built).expect("the epoch built the region"));
}

[[nodiscard]] BuiltRegion region_of(crucible::PlannedRegion planned) noexcept {
    auto [parts, figures] = std::move(planned).open();
    static_cast<void>(figures);
    return BuiltRegion{std::move(parts)};
}

// Records the ops of an iteration from the op first to the one before end, and waits for room in
// the ring.
void record_ops(TraceRig& rig, Iteration const& iteration, std::uint32_t end, std::uint32_t first = 0) {
    for (std::uint32_t op = first; op < end; ++op) {
        OpRow const row = iteration.at(Program::op_at(op));
        while (!rig.has_room())
            pause_a_moment();
        bool const is_recorded = crucible::test::with_synthetic_op(
            row.entry, row.records, row.record_count(), [&rig, &row](crucible::ValidatedOp const& valid) noexcept {
                if (row.tail.empty()) return rig.record(valid, row.scope, row.callsite, row.depth);
                return rig.record_tailed(valid, row.tail, row.scope, row.callsite, row.depth);
            });
        CRUCIBLE_FATAL_INVARIANT(is_recorded);
    }
}

// What the pipeline did with a stream.
struct Answer {
    std::uint64_t built = 0;
    std::uint64_t repeated = 0;
};

// The rows of count iterations, where iteration_of(n) gives the ones of iteration n.  They are on the
// heap, because a stream can have some hundred iterations.
template <class IterationOf>
[[nodiscard]] ::fixy::HeapArray<Iteration> make_rows(std::uint32_t count, IterationOf&& iteration_of) {
    return ::fixy::mint_heap_array_with<Iteration>(
        eff::testing::test().alloc,
        ::fixy::HeapCount<Iteration>::check(count).expect("a stream has at most kMostIterations iterations"),
        [&iteration_of](std::size_t number) noexcept {
            return iteration_of(::fixy::narrow<std::uint32_t>(number).expect("a small count"));
        });
}

// Runs a stream of iterations through a pipeline.  The ledger compares each publication with a build
// of its iteration alone.
[[nodiscard]] Answer run_stream(Ledger& ledger, ::fixy::View<Iteration const> rows) {
    std::uint32_t const count = ::fixy::narrow<std::uint32_t>(rows.size()).expect("a small count");
    auto const iteration_of = [rows](std::uint32_t iteration) noexcept -> Iteration const& {
        return *rows.get(iteration).expect("an iteration of the stream");
    };
    // The ledger gets each region before the callback borrows it, so these builds have a frame of
    // their own.
    {
        crucible::test::RigRing ring{};
        crucible::test::RigLog log{};
        crucible::TraceScratch scratch{::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 16}};
        crucible::with_background_thread(
            eff::testing::test().alloc, ring.side(), log.side(), {},
            [&](BackgroundThread const&, auto stopped) noexcept {
                for (std::uint32_t iteration = 1; iteration < count; ++iteration)
                    ledger.expect(iteration, region_of(plan_alone(log, stopped, scratch, iteration_of(iteration))));
            });
    }
    Answer answer{};
    TraceRig rig{};
    BackgroundThread::RegionReadyCall const on_ready =
        BackgroundThread::RegionReadyCall::bind<&Ledger::on_region_ready>(ledger);
    crucible::with_background_thread(eff::testing::test().alloc, rig.ring_side(), rig.log_side(),
                                     {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
                                     [&](BackgroundThread const& bt, auto stopped) noexcept {
                                         auto running =
                                             std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
                                         for (std::uint32_t iteration = 0; iteration < count; ++iteration)
                                             record_ops(rig, iteration_of(iteration), kOps);
                                         // The head of one more iteration closes the last one.
                                         record_ops(rig, iteration_of(count - 1), crucible::IterationDetector::K);
                                         CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                                         answer = Answer{.built = bt.works_built(), .repeated = bt.works_repeated()};
                                         static_cast<void>(std::move(running).stop());
                                     });
    CRUCIBLE_TEST_ASSERT(kTest, ledger.publications == count - 1 && "each iteration has one publication");
    CRUCIBLE_TEST_ASSERT(kTest, answer.built + answer.repeated == count - 1);
    return answer;
}

// True when the pipeline gave the region of the first program for the second one too.
[[nodiscard]] bool is_equal_pair(Iteration const& first, Iteration const& second) {
    Ledger ledger{};
    ::fixy::HeapArray<Iteration> const rows =
        make_rows(3, [&first, &second](std::uint32_t iteration) noexcept { return iteration == 2 ? second : first; });
    Answer const answer = run_stream(ledger, rows.view());
    CRUCIBLE_TEST_ASSERT(kTest, (answer.repeated == 1) == ledger.is_repeated(2));
    return ledger.is_repeated(2);
}

// The row that the gate holds: forty equal iterations give one build, and each one a publication.
void test_forty_equal_iterations_take_one_build() {
    PhiloxStream draws{1};
    Program program = make_program(draws);
    for (bool const moves : ::fixy::FixedArray<bool, 2>{false, true}) {
        Ledger ledger{};
        ::fixy::HeapArray<Iteration> const rows = make_rows(40, [&program, moves](std::uint32_t iteration) noexcept {
            Program now = program;
            if (moves) move_storages(now, iteration);
            return build(now);
        });
        Answer const answer = run_stream(ledger, rows.view());
        CRUCIBLE_TEST_ASSERT(kTest, answer.built == 1 && answer.repeated == 38);
    }
    ::fixy::check::pass(kTest, "  test_forty_equal_iterations_take_one_build: PASSED\n");
}

// Each change alone, at each op and record that has the fact.  A change that a region keeps gives
// the iteration a build, and one that it does not keep gives none.
void test_each_change_gets_its_answer() {
    PhiloxStream draws{2};
    Program const program = make_program(draws);
    Iteration const first = build(program);
    for (std::uint32_t number = 0; number < kChanges; ++number) {
        Change const change = change_of(number);
        bool const stays_equal = number < kFirstOfRecords;
        for (std::uint32_t op = 1; op < kOps; op += 5) {
            Iteration second = first;
            apply(second, change, op, op);
            CRUCIBLE_TEST_ASSERT(kTest, is_equal_pair(first, second) == stays_equal);
        }
    }
    ::fixy::check::pass(kTest, "  test_each_change_gets_its_answer: PASSED ({} changes)\n", kChanges);
}

// The two iterations relu(x).mul(x) and relu(x).mul(y), where y has the shape of x.  Each field of
// their records is equal, apart from the address and the generation.  But the wiring differs, so
// the second one gets a region of its own.
void test_another_tensor_of_the_same_shape_is_another_iteration() {
    PhiloxStream draws{3};
    Program same = make_program(draws);
    constexpr std::uint32_t kX = 0;
    constexpr std::uint32_t kY = 1;
    constexpr std::uint32_t kRelu = 1;
    constexpr std::uint32_t kMul = 2;
    for (std::uint32_t op = 0; op < kOps; ++op) {
        ::fixy::FixedArray<Tensor, kMostRecords> tensors{};
        for (std::uint32_t record = 0; record < kMostRecords; ++record)
            tensors.set(record_at(record), Tensor{.storage = 5});
        // The first op and the last ones make and read both tensors, so each one is known.
        if (op == 0) tensors.set(record_at(0), Tensor{.storage = kY});
        if (op == kRelu) tensors = {Tensor{.storage = kX}, Tensor{.storage = 2}, Tensor{}, Tensor{}};
        if (op == kMul) tensors = {Tensor{.storage = 2}, Tensor{.storage = kX}, Tensor{.storage = 3}, Tensor{}};
        same.tensors.set(Program::op_at(op), tensors);
    }
    Program other = same;
    other.tensors.set(Program::op_at(kMul),
                      {Tensor{.storage = 2}, Tensor{.storage = kY}, Tensor{.storage = 3}, Tensor{}});
    CRUCIBLE_TEST_ASSERT(kTest, !is_equal_pair(build(same), build(other)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_equal_pair(build(other), build(same)));

    // Two tensors become one, with no other sign: the storage of y moves to x.
    Program joined = other;
    joined.storages.set(storage_at(kY), joined.storages.at(storage_at(kX)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_equal_pair(build(other), build(joined)));
    ::fixy::check::pass(kTest, "  test_another_tensor_of_the_same_shape_is_another_iteration: PASSED\n");
}

// A program switches its gradient mode between two iterations.  The next iteration gets a region
// that states the new mode.
void test_a_switch_of_the_gradient_mode_gets_a_region() {
    PhiloxStream draws{4};
    Iteration const without = build(make_program(draws));
    Iteration with = without;
    for (std::uint32_t op = 0; op < kOps; ++op)
        apply(with, Change::grad_mode, op, 0);
    Ledger ledger{};
    ::fixy::HeapArray<Iteration> const rows =
        make_rows(6, [&without, &with](std::uint32_t iteration) noexcept { return iteration < 3 ? without : with; });
    Answer const answer = run_stream(ledger, rows.view());
    CRUCIBLE_TEST_ASSERT(kTest, answer.built == 2 && answer.repeated == 3);
    CRUCIBLE_TEST_ASSERT(kTest, ledger.is_repeated(2) && !ledger.is_repeated(3) && ledger.is_repeated(4));
    ::fixy::check::pass(kTest, "  test_a_switch_of_the_gradient_mode_gets_a_region: PASSED\n");
}

// Tensors with no address have no slot, so the generation of the storage is the one thing that
// tells two of them apart.
void test_empty_tensors_keep_their_pattern() {
    PhiloxStream draws{5};
    Program program = make_program(draws);
    // Two tensors with no address, on the storages one and other.
    auto const with_empties = [&program](std::uint32_t one, std::uint32_t other, std::uint32_t turn) noexcept {
        Program now = program;
        move_storages(now, turn);
        ::fixy::FixedArray<Tensor, kMostRecords> tensors = now.tensors.at(Program::op_at(3));
        tensors.set(record_at(0), Tensor{.storage = one, .is_empty = true});
        tensors.set(record_at(1), Tensor{.storage = other, .is_empty = true});
        now.tensors.set(Program::op_at(3), tensors);
        return build(now);
    };
    CRUCIBLE_TEST_ASSERT(kTest, is_equal_pair(with_empties(7, 7, 0), with_empties(7, 7, 1)));
    CRUCIBLE_TEST_ASSERT(kTest, is_equal_pair(with_empties(7, 8, 0), with_empties(7, 8, 1)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_equal_pair(with_empties(7, 7, 0), with_empties(7, 8, 1)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_equal_pair(with_empties(7, 8, 0), with_empties(7, 7, 1)));
    ::fixy::check::pass(kTest, "  test_empty_tensors_keep_their_pattern: PASSED\n");
}

// The allocator gives the address of a dead storage to a new one, and the front end knows no
// generation.  The build then gives two slots to one key.  The same iteration again is equal.  When
// the storages moved, the iteration gets a build, which is right too.
void test_an_address_with_two_storages() {
    PhiloxStream draws{6};
    Program program = make_program(draws);
    for (std::uint32_t storage = 0; storage < kStorages; ++storage)
        program.storages.set(storage_at(storage), Storage{.base = (std::uint64_t{storage} + 1) << 20});
    for (std::uint32_t op = 0; op < kOps; ++op) {
        ::fixy::FixedArray<Tensor, kMostRecords> tensors{};
        // The ops read storage 0 and make their output on storage 1 again and again.
        tensors.set(record_at(inputs_of(op)), Tensor{.storage = 1});
        program.tensors.set(Program::op_at(op), tensors);
    }
    Program moved = program;
    for (std::uint32_t storage = 0; storage < kStorages; ++storage)
        moved.storages.set(storage_at(storage), Storage{.base = (std::uint64_t{storage} + 100) << 20});
    CRUCIBLE_TEST_ASSERT(kTest, is_equal_pair(build(program), build(program)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_equal_pair(build(program), build(moved)));
    ::fixy::check::pass(kTest, "  test_an_address_with_two_storages: PASSED\n");
}

// The changes of the facts that a random program keeps: each one with its op and its record.
using KeptChanges = ::fixy::FixedList<::fixy::Record<Change, std::uint32_t, std::uint32_t>, 6>;

// Between two iterations a random program does nothing, moves its storages, lets two of them become
// one, reads another tensor, or changes a fact.  False when it does nothing.
[[nodiscard]] bool take_random_step(Program& program, KeptChanges& changes, PhiloxStream& draws,
                                    std::uint32_t iteration) noexcept {
    std::uint32_t const step = draw_below(draws, 9);
    if (step < 2) return false;
    if (step < 4) {
        move_storages(program, iteration);
    } else if (step == 4) {
        ::fixy::Index<kStorages> const target = storage_at(draw_below(draws, kStorages));
        program.storages.set(target, program.storages.at(storage_at(draw_below(draws, kStorages))));
    } else if (step == 5) {
        ::fixy::Index<kOps> const op = Program::op_at(draw_below(draws, kOps));
        ::fixy::Index<kMostRecords> const record = record_at(draw_below(draws, kMostRecords));
        ::fixy::FixedArray<Tensor, kMostRecords> tensors = program.tensors.at(op);
        tensors.set(record, Tensor{.storage = draw_below(draws, kStorages),
                                   .view = draw_below(draws, 3),
                                   .is_empty = draw_below(draws, 4) == 0});
        program.tensors.set(op, tensors);
    } else if (step == 6) {
        changes = {};
    } else if (changes.size() < 6) {
        static_cast<void>(changes.append(::fixy::Record<Change, std::uint32_t, std::uint32_t>{
            change_of(draw_below(draws, kChanges)), draw_below(draws, kOps), draw_below(draws, kMostRecords)}));
    }
    return true;
}

// Random programs.  The changes stay, so the base of the stage has all of them.
void test_random_programs() {
    std::uint64_t built = 0;
    std::uint64_t repeated = 0;
    for (std::uint64_t seed = 100; seed < 108; ++seed) {
        PhiloxStream draws{seed};
        Program program = make_program(draws);
        KeptChanges changes{};
        ::fixy::FixedArray<bool, kMostIterations> must_repeat{};
        ::fixy::HeapArray<Iteration> const rows = make_rows(kMostIterations, [&](std::uint32_t iteration) noexcept {
            // The first two iterations are one, because a period needs two.
            bool const stays_equal = iteration < 2 || !take_random_step(program, changes, draws, iteration);
            must_repeat.set(::fixy::Index<kMostIterations>::check(iteration).expect("a row"), stays_equal);
            Iteration made = build(program);
            for (auto const& [change, op, record] : changes)
                apply(made, change, op, record);
            return made;
        });
        Ledger ledger{};
        Answer const answer = run_stream(ledger, rows.view());
        for (std::uint32_t iteration = 2; iteration < kMostIterations; ++iteration) {
            if (must_repeat.at(::fixy::Index<kMostIterations>::check(iteration).expect("a row")))
                CRUCIBLE_TEST_ASSERT(kTest, ledger.is_repeated(iteration) && "an equal iteration got a build");
        }
        built += answer.built;
        repeated += answer.repeated;
    }
    CRUCIBLE_TEST_ASSERT(kTest, built > 500 && repeated > 500);
    ::fixy::check::pass(kTest, "  test_random_programs: PASSED ({} built, {} repeated)\n", built, repeated);
}

// The gate of the region callback, for the tests of the messages between the two stages.
class Gate final {
public:
    Gate() noexcept = default;
    Gate(Gate const&) = delete("the callback of one thread names one gate");
    Gate& operator=(Gate const&) = delete("the callback of one thread names one gate");

    void on_region_ready(crucible::MakeRegionCtx const& /*ctx*/, BackgroundThread::PublishStage const& /*stage*/,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        is_held.store_release(true);
        while (!is_open.load_acquire())
            pause_a_moment();
        last_hash = ready.region->content_hash;
        last_point = ready.reset_point;
        has_plan = ready.region->plan.is_some();
        // Each op of the region is alive.
        for (crucible::TraceEntry const& op : ready.region->ops.view())
            sum_of_schemas += op.schema_hash.raw();
        ++publications;
    }

    alignas(64)::fixy::Atomic<bool> is_held{false};
    alignas(64)::fixy::Atomic<bool> is_open{false};
    // The publish stage writes these, and the test reads them after a flush.
    std::uint32_t publications = 0;
    crucible::ContentHash last_hash{};
    crucible::StreamPoint last_point{};
    bool has_plan = false;
    std::uint64_t sum_of_schemas = 0;
};

// The parts of a case that most cases share: a gate that is open, the budget of the log, and the limits of the pipeline.
struct CaseDefaults {
    static constexpr bool kStartsOpen = true;
    static constexpr ::fixy::ByteCount kLogBudget = crucible::MetaLog::DEFAULT_BUDGET;
    [[nodiscard]] static crucible::PipelineLimits limits() noexcept { return {}; }
};

// Runs each case in a pipeline of its own.  All cases share one frame, because the compiler makes
// a whole pipeline for each type of a body.
template <class... Cases>
void run_cases() {
    for (std::uint32_t number = 0; number < sizeof...(Cases); ++number) {
        Gate gate{};
        crucible::PipelineLimits limits{};
        ::fixy::ByteCount log_budget = crucible::MetaLog::DEFAULT_BUDGET;
        ::fixy::TextView name{};
        std::uint32_t place = 0;
        const auto prepare = [&]<class Case>() noexcept {
            if (place++ != number) return;
            gate.is_open.store_release(Case::kStartsOpen);
            limits = Case::limits();
            log_budget = Case::kLogBudget;
            name = Case::kName;
        };
        (prepare.template operator()<Cases>(), ...);
        TraceRig rig{MetaIndex{0}, log_budget};
        BackgroundThread::RegionReadyCall const on_ready =
            BackgroundThread::RegionReadyCall::bind<&Gate::on_region_ready>(gate);
        crucible::with_background_thread(
            eff::testing::test().alloc, rig.ring_side(), rig.log_side(),
            {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready))), .limits = limits},
            [&](BackgroundThread const& bt, auto stopped) noexcept {
                std::uint32_t turn = 0;
                static_cast<void>(((turn++ == number && (Cases::run(gate, rig, bt, std::move(stopped)), true)) || ...));
            });
        ::fixy::check::pass(kTest, "  {}: PASSED\n", name);
    }
}

// A reset makes a region stale while it waits for the publish stage.  The next iterations are equal
// to it, so they get no build.  The publish stage kept the region, and it publishes it with the
// new reset point.
struct StaleRegion : CaseDefaults {
    static constexpr ::fixy::TextView kName{"a stale region serves the equal iterations after it"};
    static constexpr bool kStartsOpen = false;
    template <class Stopped>
    static void run(Gate& gate, TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
        PhiloxStream draws{7};
        Program const program = make_program(draws);
        Iteration const first = build(program);
        Iteration second = first;
        apply(second, Change::size, 2, 0);
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        record_ops(rig, first, kOps);
        record_ops(rig, first, kOps);
        record_ops(rig, second, kOps);
        record_ops(rig, second, crucible::IterationDetector::K);
        // The first region stands at the gate, and the second one waits behind it.
        while (!gate.is_held.load_acquire() || bt.works_built() != 2)
            pause_a_moment();
        bt.request_mark(rig.ring_total_produced());
        record_ops(rig, second, kOps, crucible::IterationDetector::K);
        record_ops(rig, second, kOps);
        record_ops(rig, second, crucible::IterationDetector::K);
        while (bt.works_repeated() != 2)
            pause_a_moment();
        gate.is_open.store_release(true);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 2 && bt.works_repeated() == 2);
        CRUCIBLE_TEST_ASSERT(kTest, gate.publications == 3 && gate.has_plan);
        CRUCIBLE_TEST_ASSERT(kTest, gate.last_point == bt.requested_reset());
        static_cast<void>(std::move(running).stop());
    }
};

// A store with one place holds the first region, and it has no place for the second one.  The
// iterations that are equal to the second one count as dropped too, and the build stage compares
// each of them with a region that no store holds.
struct RegionWithNoPlace : CaseDefaults {
    static constexpr ::fixy::TextView kName{"a region with no place serves the compare"};
    [[nodiscard]] static crucible::PipelineLimits limits() noexcept {
        crucible::PipelineLimits limits{};
        limits.region_store = ::fixy::Quantity<::fixy::unit::Element, std::uint32_t>{1};
        return limits;
    }
    template <class Stopped>
    static void run(Gate& gate, TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
        PhiloxStream draws{8};
        Program const program = make_program(draws);
        Iteration const first = build(program);
        Iteration second = first;
        apply(second, Change::size, 2, 0);
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        record_ops(rig, first, kOps);
        record_ops(rig, first, kOps);
        for (std::uint32_t iteration = 0; iteration < 5; ++iteration)
            record_ops(rig, second, kOps);
        record_ops(rig, second, crucible::IterationDetector::K);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 2 && bt.works_repeated() == 4);
        CRUCIBLE_TEST_ASSERT(kTest, gate.publications == 1);
        std::uint64_t dropped = 0;
        running.run_on_publish_stage([&dropped](BackgroundThread::PublishStageView& owner,
                                                BackgroundThread::PublishStage const& stage) noexcept {
            dropped = owner.regions_dropped_full(stage);
        });
        CRUCIBLE_TEST_ASSERT(kTest, dropped == 5 && "each iteration with no place counts");
        static_cast<void>(std::move(running).stop());
    }
};

// The base ends with the pipeline.  After a stop and a start, the first iteration gets a build, and
// the next ones do not.
struct StartWithNoBase : CaseDefaults {
    static constexpr ::fixy::TextView kName{"a start has no base"};
    template <class Stopped>
    static void run(Gate& gate, TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
        PhiloxStream draws{9};
        Iteration const rows = build(make_program(draws));
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        for (std::uint32_t iteration = 0; iteration < 4; ++iteration)
            record_ops(rig, rows, kOps);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 1);
        auto again = std::move(running).stop();
        auto running_again = std::move(again).start(::fixy::InitLoadCtx{eff::testing::init()});
        for (std::uint32_t iteration = 0; iteration < 4; ++iteration)
            record_ops(rig, rows, kOps);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 2 && bt.works_repeated() >= 3);
        CRUCIBLE_TEST_ASSERT(kTest, gate.publications == bt.works_built() + bt.works_repeated());
        static_cast<void>(std::move(running_again).stop());
    }
};

// A job of the owner publishes another region, and no queue keeps a region.  The base of the build
// stage is then neither the last published region nor a queued one.  The store keeps it, so the
// next equal iteration gets it again.
struct JobThatPublishes : CaseDefaults {
    static constexpr ::fixy::TextView kName{"a job that publishes leaves the base"};
    [[nodiscard]] static crucible::PipelineLimits limits() noexcept {
        crucible::PipelineLimits limits{};
        limits.uncompiled_queue = ::fixy::Quantity<::fixy::unit::Element, std::uint32_t>{0};
        return limits;
    }
    template <class Stopped>
    static void run(Gate& gate, TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
        PhiloxStream draws{12};
        Iteration const rows = build(make_program(draws));
        Iteration other = rows;
        apply(other, Change::size, 2, 0);
        crucible::test::RigLog log{};
        crucible::TraceScratch scratch{::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 16}};
        auto planned = ::fixy::some(plan_alone(log, stopped, scratch, other));
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        for (std::uint32_t iteration = 0; iteration < 4; ++iteration)
            record_ops(rig, rows, kOps);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        crucible::ContentHash const own = gate.last_hash;
        std::uint32_t const before = gate.publications;
        running.run_on_publish_stage([&planned](BackgroundThread::PublishStageView& owner,
                                                BackgroundThread::PublishStage const& stage) noexcept {
            crucible::MakeRegionCtx const ctx =
                eff::testing::on_thread<::fixy::concurrent::stage_thread<crucible::MakeRegionStage>>(
                    ::fixy::BgLoadCtx{eff::testing::bg()});
            crucible::PlannedRegion region = planned.take().expect("the job runs one time");
            CRUCIBLE_TEST_ASSERT(
                kTest, owner.publish_region(ctx, stage, std::move(region), crucible::StreamPoint{}, {}).is_none());
        });
        CRUCIBLE_TEST_ASSERT(kTest, gate.publications == before + 1 && gate.last_hash != own);
        record_ops(rig, rows, kOps);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, gate.publications == before + 2 && gate.last_hash == own);
        static_cast<void>(std::move(running).stop());
    }
};

// Other numerics give a region another content hash, so the iteration after the request gets a
// build although each of its ops is equal.
struct OtherNumerics : CaseDefaults {
    static constexpr ::fixy::TextView kName{"other numerics are another iteration"};
    template <class Stopped>
    static void run(Gate& gate, TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
        PhiloxStream draws{10};
        Iteration const rows = build(make_program(draws));
        crucible::FoldableNumericsHash const other = crucible::compute_numerics_hash(
            crucible::NumericsPolicy{}, crucible::decode_eager_word(1).expect("a word of the front end"));
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        for (std::uint32_t iteration = 0; iteration < 4; ++iteration)
            record_ops(rig, rows, kOps);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        crucible::ContentHash const before = gate.last_hash;
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 1 && gate.publications > 1);
        bt.request_numerics(rig.ring_total_produced(), other);
        for (std::uint32_t iteration = 0; iteration < 4; ++iteration)
            record_ops(rig, rows, kOps);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 2 && gate.last_hash != before);
        static_cast<void>(std::move(running).stop());
    }
};

// The iterations stop to have tensors after the log released the records of the first ones.  An
// iteration with no record names no position of the log, so the compare must not ask for one.
struct IterationsWithNoTensor : CaseDefaults {
    static constexpr ::fixy::TextView kName{"iterations with no tensor take one build"};
    template <class Stopped>
    static void run(Gate& /*gate*/, TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
        PhiloxStream draws{13};
        Iteration const rows = build(make_program(draws));
        Iteration bare = rows;
        for (std::uint32_t op = 0; op < kOps; ++op) {
            OpRow row = bare.at(Program::op_at(op));
            row.entry.num_inputs = 0;
            row.entry.num_outputs = 0;
            bare.set(Program::op_at(op), row);
        }
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        for (std::uint32_t iteration = 0; iteration < 3; ++iteration)
            record_ops(rig, rows, kOps);
        record_ops(rig, bare, crucible::IterationDetector::K);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 1 && rig.log_total_released().raw() != 0);
        record_ops(rig, bare, kOps, crucible::IterationDetector::K);
        for (std::uint32_t iteration = 0; iteration < 5; ++iteration)
            record_ops(rig, bare, kOps);
        record_ops(rig, bare, crucible::IterationDetector::K);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 2 && "the equal iterations with no tensor got a build");
        static_cast<void>(std::move(running).stop());
    }
};

// The records of the iterations go around the end of the log, so the compare reads some runs in two
// parts.  The smallest log has the nearest end.
struct RecordsAroundTheEnd : CaseDefaults {
    static constexpr ::fixy::TextView kName{"the records wrap in the log"};
    static constexpr ::fixy::ByteCount kLogBudget{crucible::MetaLog::MIN_CAPACITY * sizeof(TensorMeta)};
    template <class Stopped>
    static void run(Gate& gate, TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
        PhiloxStream draws{11};
        Iteration const rows = build(make_program(draws));
        std::uint64_t records = 0;
        std::uint64_t iterations = 0;
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        std::uint64_t records_of_one = 0;
        for (OpRow const& row : rows)
            records_of_one += row.record_count();
        // Two laps of the log.
        std::uint64_t const target = 2 * rig.log_view()->capacity();
        for (; records < target; records += records_of_one) {
            record_ops(rig, rows, kOps);
            if (++iterations % 512 == 0) CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        }
        record_ops(rig, rows, crucible::IterationDetector::K);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 1 && bt.works_repeated() == iterations - 2);
        CRUCIBLE_TEST_ASSERT(kTest, gate.publications == iterations - 1);
        static_cast<void>(std::move(running).stop());
    }
};

}  // namespace

int main() {
    test_forty_equal_iterations_take_one_build();
    test_each_change_gets_its_answer();
    test_another_tensor_of_the_same_shape_is_another_iteration();
    test_a_switch_of_the_gradient_mode_gets_a_region();
    test_empty_tensors_keep_their_pattern();
    test_an_address_with_two_storages();
    test_random_programs();
    run_cases<StaleRegion, RegionWithNoPlace, StartWithNoBase, JobThatPublishes, OtherNumerics, IterationsWithNoTensor,
              RecordsAroundTheEnd>();
    ::fixy::check::pass(kTest, "test_background_thread_equal_iterations: all groups passed\n");
    return 0;
}
