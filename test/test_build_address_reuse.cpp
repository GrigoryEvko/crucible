// The slots that the build of a region gives the tensors of one iteration.
// A slot holds one storage, and the key of a storage is the address of its
// first byte and the generation of its allocation, or the period of the
// allocator for a storage with an unknown generation.
//
// Op 0 writes a tensor at the address X, op 1 reads it and writes Y, and op 2
// reads Y.  In one run op 2 writes a new address Z.  In the other run X is
// dead after op 1, and the allocator gives the output of op 2 the address X.
// The two runs are one computation, so the content hash of the region must be
// the same for the two, and the new tensor at X takes a slot of its own.
//
// A view at an offset has a data pointer past the first byte of its storage,
// and it reads the slot of its base.  An op that returns the tensor that an op
// in its nest wrote, as linear returns the result of addmm, keeps the slot.
// Each read of one external storage reads one slot.
//
// An opaque op is an op that PyTorch computed and Crucible did not.  It can
// read each tensor that exists when it runs, so each slot born before it lives
// until it.

#include <crucible/BackgroundThread.h>
#include <crucible/CKernel.h>
#include <crucible/MetaLog.h>
#include <crucible/SchemaTable.h>
#include <crucible/TensorMeta.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using crucible::BackgroundThread;
using crucible::BuiltRegion;
using crucible::MetaIndex;
using crucible::MetaLog;
using crucible::TensorMeta;
using crucible::TraceRing;

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;

// Four known generations, and the unknown generations of two periods of the
// allocator.
constexpr crucible::StorageGeneration kKnownFirst = crucible::StorageGeneration::known(crucible::AllocationCount{1});
constexpr crucible::StorageGeneration kKnownSecond = crucible::StorageGeneration::known(crucible::AllocationCount{2});
constexpr crucible::StorageGeneration kKnownThird = crucible::StorageGeneration::known(crucible::AllocationCount{3});
constexpr crucible::StorageGeneration kKnownFourth = crucible::StorageGeneration::known(crucible::AllocationCount{4});
constexpr crucible::StorageGeneration kUnknownInFirstPeriod =
    crucible::StorageGeneration::unknown(crucible::AllocatorEpoch{1});
constexpr crucible::StorageGeneration kUnknownInSecondPeriod =
    crucible::StorageGeneration::unknown(crucible::AllocatorEpoch{2});

// A tensor of `elements` floats whose storage starts at the offset base of
// the memory, at element `first` of that storage, with the storage
// generation `generation`.  A tensor past the first element of its storage
// is a view.  The memory starts at the synthetic address 0x10000: the build
// reads an address as a key and never through it.
[[nodiscard]] TensorMeta vector_at(uint32_t base, uint32_t first = 0, int64_t elements = 64,
                                   crucible::StorageGeneration generation = {}) {
    TensorMeta meta{};
    meta.storage_generation = generation;
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(elements)));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    meta.storage_offset = first;
    if (first != 0) meta.set_flags(crucible::meta_flags::IS_VIEW);
    meta.data_ptr =
        crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{0x10000 + base + first * sizeof(float)});
    return meta;
}

// The rows of one work of at most CAPACITY ops, for build_trace_from.  Each op
// holds at most RECORDS tensors.
template <uint32_t CAPACITY, uint32_t RECORDS>
struct WorkOf {
    ::fixy::FixedColumns<CAPACITY, TraceRing::Entry, MetaIndex, crucible::ScopeHash, crucible::CallsiteHash,
                         crucible::OpDepth, crucible::OpTail>
        ops{};
    // The tails of the ops of the work, which the column of the tails names.
    ::fixy::FixedList<crucible::ScalarTail, 1> tails{};

    // An op of the depth that reads the inputs and writes the outputs.  Its
    // records go to the log, the inputs first.
    void push_op(crucible::test::RigLog& log, uint32_t op, ::fixy::View<const TensorMeta> inputs,
                 ::fixy::View<const TensorMeta> outputs, crucible::OpDepth depth = {}, crucible::OpTail tail = {}) {
        ::fixy::FixedArray<TensorMeta, RECORDS> records{};
        std::size_t filled = 0;
        for (const TensorMeta& meta : inputs) {
            records.set(::fixy::Index<RECORDS>::check(filled).expect("an op of the test holds at most RECORDS tensors"),
                        meta);
            ++filled;
        }
        for (const TensorMeta& meta : outputs) {
            records.set(::fixy::Index<RECORDS>::check(filled).expect("an op of the test holds at most RECORDS tensors"),
                        meta);
            ++filled;
        }
        const MetaIndex index = log.append_metas(
            ::fixy::View<const TensorMeta>{records.view()}.window(0, filled).expect("the records fit the array"));
        CRUCIBLE_TEST_ASSERT(kTest, index.is_valid());
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x7000ULL + op};
        entry.shape_hash = crucible::ShapeHash{0x8000ULL + op};
        entry.num_inputs = static_cast<uint16_t>(inputs.size());
        entry.num_outputs = static_cast<uint16_t>(outputs.size());
        // A work of the test holds at most CAPACITY ops.
        CRUCIBLE_TEST_ASSERT(
            kTest,
            ops.append(entry, index, crucible::ScopeHash{}, crucible::CallsiteHash{}, depth, std::move(tail)).is_ok());
    }

    // An op that reads the inputs and writes the outputs, with a tail of the one
    // scalar last.
    void push_with_tail(crucible::test::RigLog& log, uint32_t op, ::fixy::View<const TensorMeta> inputs,
                        ::fixy::View<const TensorMeta> outputs, crucible::ScalarTailSlot const& last) {
        const uint32_t place = ::fixy::narrow<uint32_t>(tails.size()).expect("a work of the test holds one tail");
        crucible::ScalarTail tail{};
        CRUCIBLE_TEST_ASSERT(kTest, tail.try_append_slot(last) && tails.append(tail).is_ok());
        push_op(log, op, inputs, outputs, {}, crucible::OpTail::at(place));
    }

    // An op that reads the tensor input and writes the tensor output, with a
    // tail of the one scalar last.
    void push_unary_with_tail(crucible::test::RigLog& log, uint32_t op, const TensorMeta& input,
                              const TensorMeta& output, crucible::ScalarTailSlot const& last) {
        const ::fixy::FixedArray<TensorMeta, 1> inputs{input};
        const ::fixy::FixedArray<TensorMeta, 1> outputs{output};
        push_with_tail(log, op, inputs.view(), outputs.view(), last);
    }

    // An op of the schema with no tensor, at the depth.  The opaque op of an
    // op that did not reach the Vigil (kOpaqueOpSchema) is such an op, as
    // Vigil::give_opaque_op gives it.
    void push_no_tensor(crucible::SchemaHash schema, crucible::OpDepth depth = {}) {
        TraceRing::Entry entry{};
        entry.schema_hash = schema;
        entry.shape_hash = crucible::ShapeHash{0x8100ULL};
        CRUCIBLE_TEST_ASSERT(kTest, ops.append(entry, MetaIndex::none(), crucible::ScopeHash{},
                                               crucible::CallsiteHash{}, depth, crucible::OpTail{})
                                        .is_ok());
    }

    // An op that writes the tensor output and reads no tensor.
    void push_source(crucible::test::RigLog& log, uint32_t op, const TensorMeta& output) {
        const ::fixy::FixedArray<TensorMeta, 1> outputs{output};
        push_op(log, op, {}, outputs.view());
    }

    // An op that reads the tensor input and writes the tensor output.
    void push_unary(crucible::test::RigLog& log, uint32_t op, const TensorMeta& input, const TensorMeta& output,
                    crucible::OpDepth depth = {}) {
        const ::fixy::FixedArray<TensorMeta, 1> inputs{input};
        const ::fixy::FixedArray<TensorMeta, 1> outputs{output};
        push_op(log, op, inputs.view(), outputs.view(), depth);
    }

    // The region of the work, and the count of the edges of its graph in
    // edges.  The bodies of the frame and of the epoch capture the view of the
    // log, and not the thread.
    template <class Stopped>
    [[nodiscard]] BuiltRegion build(Stopped& stopped, crucible::MetaLogConsumerView meta_log, uint32_t& edges) const {
        crucible::FoldableNumericsHash const numerics = stopped.numerics();
        return stopped.with_trace_build_state([this, meta_log, numerics,
                                               &edges](BackgroundThread::TraceBuildState& state) noexcept {
            crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
            ::fixy::Option<BuiltRegion> region{};
            scratch.arena.with_epoch<crucible::TraceGraphPlan>(
                [this, &state, meta_log, numerics, &edges, &region](crucible::TraceScratch::Epoch& epoch,
                                                                    crucible::TraceGraphSlot graph_slot) noexcept {
                    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
                    auto result =
                        BackgroundThread::build_trace_from(state, meta_log, test.alloc, test.block, epoch,
                                                           std::move(graph_slot), ops.view(), tails.view(), numerics);
                    auto built = std::move(result).expect("a work with the metadata of each op builds");
                    edges = built.graph->num_edges;
                    region = ::fixy::Option<BuiltRegion>::some(BuiltRegion{std::move(built.region)});
                });
            return std::move(region).expect("the epoch built the region");
        });
    }
};

// The offsets of the four addresses of the tensors.
constexpr uint32_t kX = 0;
constexpr uint32_t kY = 1024;
constexpr uint32_t kZ = 2048;
constexpr uint32_t kW = 3072;

// The ring and the log of a thread, and the work of one build.
template <class Work>
struct RigOf {
    crucible::test::RigLog log{};
    crucible::test::RigRing ring{};
    Work work;
    // The count of the edges of the graph of the last build.
    uint32_t edges = 0;

    RigOf() = default;
    RigOf(const RigOf&) = delete("the thread of a build holds Refs to the sides of the ring and of the log");
    RigOf& operator=(const RigOf&) = delete("the thread of a build holds Refs to the sides of the ring and of the log");

    // The region of the work, which a thread that runs no pipeline builds with
    // the numerics of a thread that never started.
    [[nodiscard]] BuiltRegion build() {
        return build_after_([](auto& /*stopped*/) noexcept {});
    }

    // The region of the work under the numerics of the start of a run.
    [[nodiscard]] BuiltRegion build_under(crucible::FoldableNumericsHash numerics) {
        return build_after_([numerics](auto& stopped) noexcept { stopped.set_numerics(numerics); });
    }

private:
    template <class Prepare>
    [[nodiscard]] BuiltRegion build_after_(Prepare prepare) {
        ::fixy::Option<BuiltRegion> region{};
        crucible::with_background_thread(
            ::foundation::effects::testing::test().alloc, ring.side(), log.side(), {},
            [this, &prepare, &region](BackgroundThread const& /*bt*/, auto stopped) noexcept {
                prepare(stopped);
                region = ::fixy::Option<BuiltRegion>::some(work.build(stopped, log.view(), edges));
            });
        return std::move(region).expect("the frame built the region");
    }
};

using Rig = RigOf<WorkOf<8, 4>>;

[[nodiscard]] crucible::SlotId input_slot(const BuiltRegion& region, uint32_t op, uint32_t input) {
    return *region.ops()
                .get(op)
                .expect("the region holds the op")
                ->input_slot_ids()
                .get(input)
                .expect("the op holds the input");
}

[[nodiscard]] crucible::SlotId output_slot(const BuiltRegion& region, uint32_t op, uint32_t output) {
    return *region.ops()
                .get(op)
                .expect("the region holds the op")
                ->output_slot_ids()
                .get(output)
                .expect("the op holds the output");
}

[[nodiscard]] crucible::StorageSource source_of(const BuiltRegion& region, uint32_t op, uint32_t input) {
    return *region.ops()
                .get(op)
                .expect("the region holds the op")
                ->input_sources()
                .get(input)
                .expect("the op holds the input");
}

// The op whose output the input reads, or the none index for another source.
[[nodiscard]] crucible::OpIndex producer(const BuiltRegion& region, uint32_t op, uint32_t input) {
    return source_of(region, op, input)
        .output()
        .match([](crucible::OpOutput written) noexcept { return written.op; },
               []() noexcept { return crucible::OpIndex::none(); });
}

[[nodiscard]] constexpr crucible::StorageSource external(uint32_t number) noexcept {
    return crucible::StorageSource::of_external(crucible::ExternalStorage{number});
}

[[nodiscard]] const crucible::TensorSlot& slot_of(const BuiltRegion& region, crucible::SlotId slot) {
    return *region.slots().get(slot.raw()).expect("the region holds the slot");
}

// The region of three ops in the work of the Rig of the caller.  The output of
// op 2 is at last_output.  The region owns its arena, and the Rig stays with
// the caller.
[[nodiscard]] BuiltRegion build_three_ops(Rig& rig, uint32_t last_output) {
    rig.work.push_source(rig.log, 0, vector_at(kX));
    rig.work.push_unary(rig.log, 1, vector_at(kX), vector_at(kY));
    rig.work.push_unary(rig.log, 2, vector_at(kY), vector_at(last_output));
    return rig.build();
}

// True when each run of a region is empty: the region holds no parcel, as the
// default region does.
[[nodiscard]] bool has_no_run(const BuiltRegion& region) {
    return region.ops().size() == 0 && region.metas().size() == 0 && region.scalars().size() == 0
        && region.sources().size() == 0 && region.slot_ids().size() == 0 && region.slots().size() == 0;
}

// A move takes the parcel of a region, and a move assignment does the same,
// so each View of the source is empty after it.  The target
// holds the runs of the build, with the same hash.
void test_moved_from_region_has_no_run() {
    Rig rig;
    BuiltRegion region = build_three_ops(rig, kZ);
    const size_t ops = region.ops().size();
    const size_t slots = region.slots().size();
    const crucible::ContentHash hash = region.content_hash();
    CRUCIBLE_TEST_ASSERT(kTest, ops == 3 && slots > 0);

    BuiltRegion moved{std::move(region)};
    CRUCIBLE_TEST_ASSERT(kTest, has_no_run(region));
    CRUCIBLE_TEST_ASSERT(kTest, moved.ops().size() == ops && moved.slots().size() == slots);
    CRUCIBLE_TEST_ASSERT(kTest, moved.content_hash() == hash);

    BuiltRegion assigned{};
    CRUCIBLE_TEST_ASSERT(kTest, has_no_run(assigned));
    assigned = std::move(moved);
    CRUCIBLE_TEST_ASSERT(kTest, has_no_run(moved));
    CRUCIBLE_TEST_ASSERT(kTest, assigned.ops().size() == ops && assigned.slots().size() == slots);
    CRUCIBLE_TEST_ASSERT(kTest, assigned.content_hash()
                                    == crucible::compute_content_hash(assigned.ops(), assigned.numerics()));
    ::fixy::check::pass(kTest, "  test_moved_from_region_has_no_run: PASSED\n");
}

void test_reused_address_keeps_the_hash() {
    Rig fresh_rig;
    Rig reused_rig;
    const BuiltRegion fresh = build_three_ops(fresh_rig, kZ);
    const BuiltRegion reused = build_three_ops(reused_rig, kX);
    CRUCIBLE_TEST_ASSERT(
        kTest, fresh.content_hash() == reused.content_hash()
                   && "the content hash does not depend on the address that the allocator gives a new tensor");
    CRUCIBLE_TEST_ASSERT(kTest, fresh.content_hash() == crucible::compute_content_hash(fresh.ops(), fresh.numerics()));
    CRUCIBLE_TEST_ASSERT(kTest,
                         reused.content_hash() == crucible::compute_content_hash(reused.ops(), reused.numerics()));
    ::fixy::check::pass(kTest, "  test_reused_address_keeps_the_hash: PASSED\n");
}

// The output of op 2 at the address of the dead output of op 0 is a new
// storage: it takes a slot of its own, and the slot of op 0 dies at op 1.
void test_reused_address_gets_a_new_slot() {
    Rig rig;
    const BuiltRegion reused = build_three_ops(rig, kX);
    CRUCIBLE_TEST_ASSERT(kTest, reused.slots().size() == 3
                                    && "a new storage at the address of a dead one takes a slot of its own");
    const crucible::SlotId first = output_slot(reused, 0, 0);
    const crucible::SlotId last = output_slot(reused, 2, 0);
    CRUCIBLE_TEST_ASSERT(kTest, first != last);
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(reused, first).death_op == crucible::OpIndex{1});
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(reused, last).birth_op == crucible::OpIndex{2});
    CRUCIBLE_TEST_ASSERT(kTest, !slot_of(reused, first).is_external && !slot_of(reused, last).is_external);
    ::fixy::check::pass(kTest, "  test_reused_address_gets_a_new_slot: PASSED\n");
}

// Op 0 writes the base B of 64 floats.  Op 1 reads the view of B from element
// 16, op 2 returns the view of B from element 32, and op 3 reads that view.
// Each view has the slot of B and the producer of the last write of B.
void test_view_at_an_offset_reads_its_base() {
    Rig rig;
    rig.work.push_source(rig.log, 0, vector_at(kX));
    rig.work.push_unary(rig.log, 1, vector_at(kX, 16, 48), vector_at(kY));
    rig.work.push_unary(rig.log, 2, vector_at(kX), vector_at(kX, 32, 32));
    rig.work.push_unary(rig.log, 3, vector_at(kX, 32, 32), vector_at(kZ));
    const BuiltRegion region = rig.build();

    const crucible::SlotId base = output_slot(region, 0, 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         region.slots().size() == 3 && "the views of B take the slot of B, and no external slot");
    CRUCIBLE_TEST_ASSERT(kTest, input_slot(region, 1, 0) == base && producer(region, 1, 0) == crucible::OpIndex{0}
                                    && "a view at an offset reads the slot of its base");
    CRUCIBLE_TEST_ASSERT(kTest,
                         output_slot(region, 2, 0) == base && "a view that an op returns keeps the slot of its base");
    CRUCIBLE_TEST_ASSERT(kTest, input_slot(region, 3, 0) == base && producer(region, 3, 0) == crucible::OpIndex{2});
    CRUCIBLE_TEST_ASSERT(kTest, !slot_of(region, base).is_external);
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(region, base).nbytes == 64 * sizeof(float)
                                    && "the slot holds the span of each view of B");
    ::fixy::check::pass(kTest, "  test_view_at_an_offset_reads_its_base: PASSED\n");
}

// Op 1 of depth 0 returns the tensor R that op 0 of depth 1, in its nest,
// wrote.  The record is in post-order, so op 0 comes first.  R is one
// storage, so the two outputs have one slot.  Op 2 of depth 0 writes R again
// after op 1: op 1 is no op of the nest of op 2, so the output of op 2 is a
// new storage at a reused address.
void test_return_of_the_nest_keeps_the_slot() {
    Rig rig;
    rig.work.push_unary(rig.log, 0, vector_at(kX), vector_at(kY), crucible::OpDepth{1});
    rig.work.push_unary(rig.log, 1, vector_at(kX), vector_at(kY), crucible::OpDepth{0});
    rig.work.push_unary(rig.log, 2, vector_at(kZ), vector_at(kY), crucible::OpDepth{0});
    const BuiltRegion region = rig.build();

    CRUCIBLE_TEST_ASSERT(kTest, output_slot(region, 1, 0) == output_slot(region, 0, 0)
                                    && "the tensor of the nest keeps its slot");
    CRUCIBLE_TEST_ASSERT(kTest,
                         output_slot(region, 2, 0) != output_slot(region, 1, 0) && "a sibling writes a new storage");

    // The nest of linear in the record of an MLP: copy_ of depth 2 writes the
    // bias into the result R in place, addmm of depth 1 writes R, and linear
    // of depth 0 returns R.  The three outputs are one storage.
    Rig chain;
    const ::fixy::FixedArray<TensorMeta, 2> copy_inputs{vector_at(kY), vector_at(kZ)};
    const ::fixy::FixedArray<TensorMeta, 1> result{vector_at(kY)};
    chain.work.push_op(chain.log, 0, copy_inputs.view(), result.view(), crucible::OpDepth{2});
    chain.work.push_unary(chain.log, 1, vector_at(kX), vector_at(kY), crucible::OpDepth{1});
    chain.work.push_unary(chain.log, 2, vector_at(kX), vector_at(kY), crucible::OpDepth{0});
    const BuiltRegion nested = chain.build();
    const crucible::SlotId copied = output_slot(nested, 0, 0);
    CRUCIBLE_TEST_ASSERT(kTest, output_slot(nested, 1, 0) == copied && output_slot(nested, 2, 0) == copied);
    CRUCIBLE_TEST_ASSERT(kTest, input_slot(nested, 0, 0) == copied);
    ::fixy::check::pass(kTest, "  test_return_of_the_nest_keeps_the_slot: PASSED\n");
}

// The ops of the first layer of the MLP of test_region_ops.py, in the order
// of the record: copy_ of depth 2 writes the bias into the new result R in
// place, addmm of depth 1 writes R, linear of depth 0 returns R, and relu
// reads R.  copy_ meets R first, as an input, but addmm made R, so R is a
// slot of the region and takes bytes of the pool.  A parameter W that a
// nested op meets first and that its parent reads and returns stays external.
void test_result_of_a_nest_is_internal() {
    Rig mlp;
    const ::fixy::FixedArray<TensorMeta, 2> copy_inputs{vector_at(kY), vector_at(kZ)};
    const ::fixy::FixedArray<TensorMeta, 2> addmm_inputs{vector_at(kZ), vector_at(kX)};
    const ::fixy::FixedArray<TensorMeta, 2> linear_inputs{vector_at(kX), vector_at(kZ)};
    const ::fixy::FixedArray<TensorMeta, 1> result{vector_at(kY)};
    mlp.work.push_op(mlp.log, 0, copy_inputs.view(), result.view(), crucible::OpDepth{2});
    mlp.work.push_op(mlp.log, 1, addmm_inputs.view(), result.view(), crucible::OpDepth{1});
    mlp.work.push_op(mlp.log, 2, linear_inputs.view(), result.view(), crucible::OpDepth{0});
    mlp.work.push_unary(mlp.log, 3, vector_at(kY), vector_at(kW));
    const BuiltRegion layer = mlp.build();

    const crucible::SlotId made = output_slot(layer, 2, 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         !slot_of(layer, made).is_external && "the result that addmm makes is a slot of the region");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(layer, made).birth_op == crucible::OpIndex{0}
                                    && slot_of(layer, made).death_op == crucible::OpIndex{3});
    CRUCIBLE_TEST_ASSERT(kTest, input_slot(layer, 3, 0) == made && producer(layer, 3, 0) == crucible::OpIndex{2});
    CRUCIBLE_TEST_ASSERT(kTest,
                         slot_of(layer, input_slot(layer, 0, 1)).is_external && "the bias lives before the region");
    CRUCIBLE_TEST_ASSERT(kTest,
                         slot_of(layer, input_slot(layer, 1, 1)).is_external && "the input x lives before the region");

    Rig param;
    param.work.push_unary(param.log, 0, vector_at(kX), vector_at(kX), crucible::OpDepth{1});
    param.work.push_unary(param.log, 1, vector_at(kX), vector_at(kX), crucible::OpDepth{0});
    const BuiltRegion returned = param.build();
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(returned, output_slot(returned, 1, 0)).is_external
                                    && "a storage that the parent reads lives before it");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(returned, output_slot(returned, 1, 0)).birth_op == crucible::OpIndex{0});
    ::fixy::check::pass(kTest, "  test_result_of_a_nest_is_internal: PASSED\n");
}

// The same ops under the default policy, under the strict tier, and under
// the default policy with the host that flushes denormal floats give three
// content hashes.  Each region keeps the numerics hash that its content hash
// folds.
void test_numerics_policy_moves_the_hash() {
    Rig ordered_rig;
    const BuiltRegion ordered = build_three_ops(ordered_rig, kZ);
    CRUCIBLE_TEST_ASSERT(kTest, ordered.numerics() == crucible::kDefaultNumerics);

    crucible::NumericsPolicy strict_policy{};
    strict_policy.determinism = crucible::ReductionDeterminism::BITEXACT_STRICT;
    const crucible::EagerNumerics flushing =
        crucible::EagerNumerics{}.with_mode(::foundation::core::kFpModeFlushToZero);
    const crucible::FoldableNumericsHash strict =
        crucible::compute_numerics_hash(strict_policy, crucible::EagerNumerics{});
    const crucible::FoldableNumericsHash flushed =
        crucible::compute_numerics_hash(crucible::NumericsPolicy{}, flushing);
    const auto check_under = [&ordered](crucible::FoldableNumericsHash numerics) {
        Rig rig;
        rig.work.push_source(rig.log, 0, vector_at(kX));
        rig.work.push_unary(rig.log, 1, vector_at(kX), vector_at(kY));
        rig.work.push_unary(rig.log, 2, vector_at(kY), vector_at(kZ));
        const BuiltRegion region = rig.build_under(numerics);
        CRUCIBLE_TEST_ASSERT(kTest, region.numerics() == numerics);
        CRUCIBLE_TEST_ASSERT(kTest, region.content_hash() != ordered.content_hash()
                                        && "the numerics of the run separate two regions");
        CRUCIBLE_TEST_ASSERT(kTest, region.content_hash() == crucible::compute_content_hash(region.ops(), numerics));
    };
    check_under(strict);
    check_under(flushed);
    CRUCIBLE_TEST_ASSERT(kTest, strict != flushed);
    ::fixy::check::pass(kTest, "  test_numerics_policy_moves_the_hash: PASSED\n");
}

// The region of an op that writes two outputs of one shape at X and Y, as
// std_mean does, and of an op that reads them: in the order of the outputs, or
// in the other order.
[[nodiscard]] BuiltRegion build_two_outputs(Rig& rig, bool is_swapped) {
    const ::fixy::FixedArray<TensorMeta, 2> outputs{vector_at(kX), vector_at(kY)};
    const ::fixy::FixedArray<TensorMeta, 2> swapped{vector_at(kY), vector_at(kX)};
    const ::fixy::FixedArray<TensorMeta, 1> result{vector_at(kZ)};
    rig.work.push_op(rig.log, 0, {}, outputs.view());
    rig.work.push_op(rig.log, 1, is_swapped ? swapped.view() : outputs.view(), result.view());
    return rig.build();
}

// Each input names the output that it reads.  Two programs that read the two
// outputs of one op in two orders have the same ops, the same metadata and the
// same producers, and they compute two results.  So their hashes differ.
void test_swapped_outputs_give_two_hashes() {
    Rig forward_rig;
    Rig swapped_rig;
    const BuiltRegion forward = build_two_outputs(forward_rig, false);
    const BuiltRegion swapped = build_two_outputs(swapped_rig, true);
    const auto first = crucible::StorageSource::of_output(crucible::OpIndex{0}, 0);
    const auto second = crucible::StorageSource::of_output(crucible::OpIndex{0}, 1);
    CRUCIBLE_TEST_ASSERT(kTest, source_of(forward, 1, 0) == first && source_of(forward, 1, 1) == second);
    CRUCIBLE_TEST_ASSERT(kTest, source_of(swapped, 1, 0) == second && source_of(swapped, 1, 1) == first);
    CRUCIBLE_TEST_ASSERT(kTest, forward.content_hash() != swapped.content_hash()
                                    && "the order of the reads of two outputs is a part of the hash");
    ::fixy::check::pass(kTest, "  test_swapped_outputs_give_two_hashes: PASSED\n");
}

// The region of two ops, which read external storages at two offsets and write
// two others.
[[nodiscard]] BuiltRegion build_two_reads(Rig& rig, uint32_t first_read, uint32_t second_read) {
    constexpr uint32_t kFirstResult = 4096;
    constexpr uint32_t kSecondResult = 5120;
    rig.work.push_unary(rig.log, 0, vector_at(first_read), vector_at(kFirstResult));
    rig.work.push_unary(rig.log, 1, vector_at(second_read), vector_at(kSecondResult));
    return rig.build();
}

// The external storages have the numbers of their first reads.  Two reads of one
// storage and reads of two storages have two hashes, as a program that reads
// one buffer two times and a program that reads two buffers.  The addresses of
// the storages do not move the hash.
void test_external_storages_have_numbers() {
    Rig one_rig;
    Rig two_rig;
    Rig moved_rig;
    const BuiltRegion one_storage = build_two_reads(one_rig, kX, kX);
    const BuiltRegion two_storages = build_two_reads(two_rig, kX, kY);
    const BuiltRegion moved = build_two_reads(moved_rig, kZ, kX);
    CRUCIBLE_TEST_ASSERT(kTest,
                         source_of(one_storage, 0, 0) == external(0) && source_of(one_storage, 1, 0) == external(0));
    CRUCIBLE_TEST_ASSERT(kTest,
                         source_of(two_storages, 0, 0) == external(0) && source_of(two_storages, 1, 0) == external(1));
    CRUCIBLE_TEST_ASSERT(kTest, one_storage.content_hash() != two_storages.content_hash()
                                    && "a read of another external storage is a part of the hash");
    CRUCIBLE_TEST_ASSERT(kTest, moved.content_hash() == two_storages.content_hash()
                                    && "the address of an external storage is no part of the hash");
    ::fixy::check::pass(kTest, "  test_external_storages_have_numbers: PASSED\n");
}

[[nodiscard]] crucible::StorageSource output_source(const BuiltRegion& region, uint32_t op, uint32_t output) {
    return *region.ops()
                .get(op)
                .expect("the region holds the op")
                ->output_sources()
                .get(output)
                .expect("the op holds the output");
}

// The region of an op that reads two external storages, and of an op that reads
// its result Z and gives a tensor on the storage at the offset target.  Each
// tensor has the shape and the generation of the other ones, but for the
// address.
[[nodiscard]] BuiltRegion build_result_at(Rig& rig, uint32_t target, crucible::StorageGeneration generation) {
    const ::fixy::FixedArray<TensorMeta, 2> reads{vector_at(kX, 0, 64, kKnownFirst), vector_at(kY, 0, 64, kKnownFirst)};
    const ::fixy::FixedArray<TensorMeta, 1> result{vector_at(kZ, 0, 64, kKnownFirst)};
    rig.work.push_op(rig.log, 0, reads.view(), result.view());
    rig.work.push_unary(rig.log, 1, vector_at(kZ, 0, 64, kKnownFirst), vector_at(target, 0, 64, generation));
    return rig.build();
}

// Each output names its storage before the op.  resize_ writes in place when its
// storage is large enough, and takes a new storage when it is not.  set_ of a
// storage gives a tensor on a storage that no input names.  The schema, the
// shapes and the inputs are the same in each of these programs, so only the
// source of the output separates their hashes.
void test_outputs_name_their_storage() {
    constexpr uint32_t kNew = 4096;
    Rig in_place_rig;
    Rig fresh_rig;
    Rig first_rig;
    Rig second_rig;
    const BuiltRegion in_place = build_result_at(in_place_rig, kZ, kKnownFirst);
    const BuiltRegion fresh = build_result_at(fresh_rig, kNew, kKnownFirst);
    const BuiltRegion on_first = build_result_at(first_rig, kX, kKnownFirst);
    const BuiltRegion on_second = build_result_at(second_rig, kY, kKnownFirst);
    CRUCIBLE_TEST_ASSERT(kTest, output_source(in_place, 0, 0) == crucible::StorageSource{}
                                    && output_source(in_place, 1, 0)
                                           == crucible::StorageSource::of_output(crucible::OpIndex{0}, 0));
    CRUCIBLE_TEST_ASSERT(kTest, output_source(fresh, 1, 0) == crucible::StorageSource{});
    CRUCIBLE_TEST_ASSERT(kTest,
                         output_source(on_first, 1, 0) == external(0) && output_source(on_second, 1, 0) == external(1));
    CRUCIBLE_TEST_ASSERT(kTest, in_place.content_hash() != fresh.content_hash()
                                    && "a write in place and a new storage are two programs");
    CRUCIBLE_TEST_ASSERT(kTest, on_first.content_hash() != on_second.content_hash()
                                    && "a result on another storage is another program");

    // A new storage at the address of a dead one has no source, so the address
    // that the allocator gives does not move the hash.
    Rig reused_rig;
    const BuiltRegion reused = build_result_at(reused_rig, kZ, kKnownSecond);
    CRUCIBLE_TEST_ASSERT(kTest, output_source(reused, 1, 0) == crucible::StorageSource{}
                                    && reused.content_hash() == fresh.content_hash());

    // Two outputs of one op on one storage: the second one names the first.
    Rig pair_rig;
    const ::fixy::FixedArray<TensorMeta, 2> pair{vector_at(kX, 0, 64, kKnownFirst), vector_at(kX, 32, 32, kKnownFirst)};
    pair_rig.work.push_op(pair_rig.log, 0, {}, pair.view());
    const BuiltRegion one_storage = pair_rig.build();
    CRUCIBLE_TEST_ASSERT(kTest, output_source(one_storage, 0, 1)
                                    == crucible::StorageSource::of_output(crucible::OpIndex{0}, 0));
    ::fixy::check::pass(kTest, "  test_outputs_name_their_storage: PASSED\n");
}

// Two ops read the external storage X, the first one at the first element
// and the second one at element 8.  The two reads have one external slot and
// no producer.
void test_reads_of_an_external_take_one_slot() {
    Rig rig;
    rig.work.push_unary(rig.log, 0, vector_at(kX), vector_at(kY));
    rig.work.push_unary(rig.log, 1, vector_at(kX, 8, 56), vector_at(kZ));
    const BuiltRegion region = rig.build();

    const crucible::SlotId external = input_slot(region, 0, 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         input_slot(region, 1, 0) == external && "each read of one external storage reads one slot");
    CRUCIBLE_TEST_ASSERT(kTest, !producer(region, 1, 0).is_valid());
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(region, external).is_external
                                    && slot_of(region, external).death_op == crucible::OpIndex{1});
    CRUCIBLE_TEST_ASSERT(kTest, region.slots().size() == 3);
    ::fixy::check::pass(kTest, "  test_reads_of_an_external_take_one_slot: PASSED\n");
}

// Op 0 writes X with the generation 1, and op 1 reads it, so X dies after op
// 1.  An op that the recorder does not see makes a new storage at X with the
// generation 3, and op 2 reads it.  The new storage lives before the region,
// so its read takes an external slot of its own, with no producer.  With no
// generation, the key of the address alone cannot tell the two storages
// apart, and the read of op 2 reads the slot that op 0 wrote.
void test_new_storage_at_a_dead_address_is_a_new_input() {
    Rig known;
    known.work.push_source(known.log, 0, vector_at(kX, 0, 64, kKnownFirst));
    known.work.push_unary(known.log, 1, vector_at(kX, 0, 64, kKnownFirst), vector_at(kY, 0, 64, kKnownSecond));
    known.work.push_unary(known.log, 2, vector_at(kX, 0, 64, kKnownThird), vector_at(kZ, 0, 64, kKnownFourth));
    const BuiltRegion fresh = known.build();
    const crucible::SlotId written = output_slot(fresh, 0, 0);
    const crucible::SlotId read = input_slot(fresh, 2, 0);
    CRUCIBLE_TEST_ASSERT(kTest, read != written && "a new storage at the address of a dead one is a new input");
    CRUCIBLE_TEST_ASSERT(kTest, !producer(fresh, 2, 0).is_valid() && "no op of the region wrote the new storage");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(fresh, read).is_external);
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(fresh, written).death_op == crucible::OpIndex{1}
                                    && "the dead storage dies at its last read");
    CRUCIBLE_TEST_ASSERT(kTest, fresh.slots().size() == 4);

    Rig unknown;
    unknown.work.push_source(unknown.log, 0, vector_at(kX));
    unknown.work.push_unary(unknown.log, 1, vector_at(kX), vector_at(kY));
    unknown.work.push_unary(unknown.log, 2, vector_at(kX), vector_at(kZ));
    const BuiltRegion merged = unknown.build();
    CRUCIBLE_TEST_ASSERT(kTest, input_slot(merged, 2, 0) == output_slot(merged, 0, 0)
                                    && producer(merged, 2, 0) == crucible::OpIndex{0}
                                    && "with no generation, a read at the address reads the slot of the address");
    ::fixy::check::pass(kTest, "  test_new_storage_at_a_dead_address_is_a_new_input: PASSED\n");
}

// Op 0 writes X with the generation 1.  Op 1 reads Y and writes X again with
// the same generation: the same storage, which lives across op 1, as a buffer
// that an op fills in place.  The key with the generation names one storage,
// so the two outputs have one slot.  With no generation, op 1 shows no read
// of X, no view and no write in its nest, so its output at X takes a slot of
// its own.
void test_output_with_the_same_generation_keeps_the_slot() {
    Rig known;
    known.work.push_source(known.log, 0, vector_at(kX, 0, 64, kKnownFirst));
    known.work.push_unary(known.log, 1, vector_at(kY, 0, 64, kKnownSecond), vector_at(kX, 0, 64, kKnownFirst));
    const BuiltRegion same = known.build();
    CRUCIBLE_TEST_ASSERT(kTest, output_slot(same, 1, 0) == output_slot(same, 0, 0) && "one generation is one storage");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(same, output_slot(same, 0, 0)).death_op == crucible::OpIndex{1});

    Rig unknown;
    unknown.work.push_source(unknown.log, 0, vector_at(kX));
    unknown.work.push_unary(unknown.log, 1, vector_at(kY), vector_at(kX));
    const BuiltRegion split = unknown.build();
    CRUCIBLE_TEST_ASSERT(kTest, output_slot(split, 1, 0) != output_slot(split, 0, 0)
                                    && "with no generation, an output that the op does not read is a new storage");
    ::fixy::check::pass(kTest, "  test_output_with_the_same_generation_keeps_the_slot: PASSED\n");
}

// Op 0 adds into the storage U at X in place, in the first period of the
// allocator, and op 1 reads U in that period.  While the front end records,
// its allocator gives each new storage a known generation, so the key of X in
// one period names U, and op 1 reads the slot that op 0 wrote.  A replay then
// starts the second period, frees U, and makes a new storage at X with an
// allocator that gives no generation.  Op 2 reads it in the second period.
// Its key holds the second period, so its read takes an external slot of its
// own, with no producer.  With no period in the key, the read of op 2 reads
// the slot that op 0 wrote.
void test_unknown_storage_of_another_period_is_a_new_input() {
    Rig periods;
    periods.work.push_unary(periods.log, 0, vector_at(kX, 0, 64, kUnknownInFirstPeriod),
                            vector_at(kX, 0, 64, kUnknownInFirstPeriod));
    periods.work.push_unary(periods.log, 1, vector_at(kX, 0, 64, kUnknownInFirstPeriod),
                            vector_at(kY, 0, 64, kKnownFirst));
    periods.work.push_unary(periods.log, 2, vector_at(kX, 0, 64, kUnknownInSecondPeriod),
                            vector_at(kZ, 0, 64, kKnownSecond));
    const BuiltRegion region = periods.build();

    const crucible::SlotId first = input_slot(region, 0, 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         output_slot(region, 0, 0) == first && "an in-place op writes the storage that it reads");
    CRUCIBLE_TEST_ASSERT(kTest, input_slot(region, 1, 0) == first && producer(region, 1, 0) == crucible::OpIndex{0}
                                    && "one period keeps one storage at one address");
    const crucible::SlotId later = input_slot(region, 2, 0);
    CRUCIBLE_TEST_ASSERT(kTest, later != first && "a storage of another period at the address is a new input");
    CRUCIBLE_TEST_ASSERT(kTest, !producer(region, 2, 0).is_valid() && slot_of(region, later).is_external);
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(region, first).death_op == crucible::OpIndex{1}
                                    && "the storage of the first period dies at op 1");
    CRUCIBLE_TEST_ASSERT(kTest, region.slots().size() == 4);
    ::fixy::check::pass(kTest, "  test_unknown_storage_of_another_period_is_a_new_input: PASSED\n");
}

// The barrier of an opaque op.  Op 0 writes X, op 1 reads X and writes Y, op 2
// is an opaque op, and op 3 reads Y and writes Z.  The opaque op can read
// each tensor that exists when it runs, so X lives until op 2, and not only
// until its last recorded read at op 1.  Y lives past op 2 already, and Z is
// born after it, so the barrier moves neither.  The same work with an op of
// no tensor in the place of the opaque op keeps X until op 1, and the two
// regions have two content hashes.
void test_opaque_op_holds_each_slot_born_before_it() {
    const auto build = [](Rig& rig, bool is_opaque) {
        rig.work.push_source(rig.log, 0, vector_at(kX));
        rig.work.push_unary(rig.log, 1, vector_at(kX), vector_at(kY));
        rig.work.push_no_tensor(is_opaque ? crucible::kOpaqueOpSchema : crucible::SchemaHash{0x7002ULL});
        rig.work.push_unary(rig.log, 3, vector_at(kY), vector_at(kZ));
        return rig.build();
    };
    Rig opaque_rig;
    Rig plain_rig;
    const BuiltRegion opaque = build(opaque_rig, true);
    const BuiltRegion plain = build(plain_rig, false);

    CRUCIBLE_TEST_ASSERT(kTest, opaque.ops().size() == 4
                                    && opaque.ops().get(2).expect("the region holds op 2")->schema_hash
                                           == crucible::kOpaqueOpSchema
                                    && "the region holds the opaque op as an op");
    const crucible::SlotId x_slot = output_slot(opaque, 0, 0);
    const crucible::SlotId y_slot = output_slot(opaque, 1, 0);
    const crucible::SlotId z_slot = output_slot(opaque, 3, 0);
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(opaque, x_slot).death_op == crucible::OpIndex{2}
                                    && "a slot born before the opaque op lives until it");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(opaque, y_slot).death_op == crucible::OpIndex{3}
                                    && "a slot that lives past the opaque op keeps its death");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(opaque, z_slot).birth_op == crucible::OpIndex{3}
                                    && slot_of(opaque, z_slot).death_op == crucible::OpIndex{3}
                                    && "a slot born after the opaque op keeps its life");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(plain, output_slot(plain, 0, 0)).death_op == crucible::OpIndex{1}
                                    && "with no opaque op, a slot dies at its last read");
    CRUCIBLE_TEST_ASSERT(kTest, opaque.content_hash() != plain.content_hash()
                                    && opaque.content_hash()
                                           == crucible::compute_content_hash(opaque.ops(), opaque.numerics()));
    ::fixy::check::pass(kTest, "  test_opaque_op_holds_each_slot_born_before_it: PASSED\n");
}

// The barrier of an op with a tensor that has no record.  Op 0 writes X, op 1
// reads X and writes Y, op 2 reads Y and writes Z, and op 3 reads Z.  The tail
// of op 2 says that one of its tensors has no record, as a concatenation of
// more tensors than an entry holds.  That tensor can be X, so X lives until op
// 2, and not only until its last recorded read at op 1.  With a tail that
// holds the length of a list in its place, X dies at op 1.
void test_op_with_a_tensor_left_out_holds_each_slot_born_before_it() {
    const auto build = [](Rig& rig, crucible::ScalarTailSlot const& last) {
        rig.work.push_source(rig.log, 0, vector_at(kX));
        rig.work.push_unary(rig.log, 1, vector_at(kX), vector_at(kY));
        rig.work.push_unary_with_tail(rig.log, 2, vector_at(kY), vector_at(kZ), last);
        rig.work.push_unary(rig.log, 3, vector_at(kZ), vector_at(kW));
        return rig.build();
    };
    Rig left_out_rig;
    Rig complete_rig;
    const BuiltRegion left_out =
        build(left_out_rig, crucible::ScalarTailSlot{.value = 1, .role = crucible::TailRole::LEFT_OUT});
    const BuiltRegion complete = build(complete_rig, crucible::ScalarTailSlot{.position = crucible::kSaturatedLengths,
                                                                              .role = crucible::TailRole::LENGTH});

    CRUCIBLE_TEST_ASSERT(kTest, slot_of(left_out, output_slot(left_out, 0, 0)).death_op == crucible::OpIndex{2}
                                    && "a slot born before the op lives until it");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(left_out, output_slot(left_out, 1, 0)).death_op == crucible::OpIndex{2});
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(left_out, output_slot(left_out, 2, 0)).death_op == crucible::OpIndex{3}
                                    && "a slot that lives past the op keeps its death");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(left_out, output_slot(left_out, 3, 0)).birth_op == crucible::OpIndex{3}
                                    && slot_of(left_out, output_slot(left_out, 3, 0)).death_op == crucible::OpIndex{3}
                                    && "a slot born after the op keeps its life");
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(complete, output_slot(complete, 0, 0)).death_op == crucible::OpIndex{1}
                                    && "with a record for each tensor, a slot dies at its last read");
    ::fixy::check::pass(kTest, "  test_op_with_a_tensor_left_out_holds_each_slot_born_before_it: PASSED\n");
}

// An op with a tensor that has no record can give a result on the storage of
// that tensor, as set_ gives a tensor on the storage of its argument.  Op 0
// writes X, and op 1 reads Y, hides a storage and gives a result at X and one
// at Z.  X has no generation, and op 1 shows no read of it.  The result at X is
// the storage of X, so it keeps the slot of X, and the read of op 2 finds it.
// The result at Z can be a storage that lived before op 1, so its slot is
// external.  With no hidden storage, the two results are new storages.
void test_result_on_a_hidden_storage_keeps_the_storage() {
    const auto build = [](Rig& rig, crucible::TailRole role) {
        const ::fixy::FixedArray<TensorMeta, 1> source{vector_at(kY)};
        const ::fixy::FixedArray<TensorMeta, 2> results{vector_at(kX), vector_at(kZ)};
        rig.work.push_source(rig.log, 0, vector_at(kX));
        const bool is_left_out = role == crucible::TailRole::LEFT_OUT;
        rig.work.push_with_tail(
            rig.log, 1, source.view(), results.view(),
            crucible::ScalarTailSlot{.value = is_left_out ? 1 : 0,
                                     .position = is_left_out ? uint8_t{0} : crucible::kSaturatedLengths,
                                     .role = role});
        rig.work.push_unary(rig.log, 2, vector_at(kX), vector_at(kW));
        return rig.build();
    };
    Rig hidden_rig;
    Rig plain_rig;
    const BuiltRegion hidden = build(hidden_rig, crucible::TailRole::LEFT_OUT);
    const BuiltRegion plain = build(plain_rig, crucible::TailRole::LENGTH);

    const crucible::SlotId x_slot = output_slot(hidden, 0, 0);
    CRUCIBLE_TEST_ASSERT(kTest, output_slot(hidden, 1, 0) == x_slot && input_slot(hidden, 2, 0) == x_slot
                                    && slot_of(hidden, x_slot).death_op == crucible::OpIndex{2}
                                    && "the result on the hidden storage is the storage");
    CRUCIBLE_TEST_ASSERT(kTest, !slot_of(hidden, x_slot).is_external);
    CRUCIBLE_TEST_ASSERT(kTest, slot_of(hidden, output_slot(hidden, 1, 1)).is_external
                                    && "a result that can be an older storage takes no bytes of the pool");
    CRUCIBLE_TEST_ASSERT(kTest, output_slot(plain, 1, 0) != output_slot(plain, 0, 0));
    CRUCIBLE_TEST_ASSERT(kTest, !slot_of(plain, output_slot(plain, 1, 1)).is_external);

    // The read of Y takes the number zero.  So the result at Z, which names its
    // storage first, takes the number one.
    CRUCIBLE_TEST_ASSERT(kTest,
                         output_source(hidden, 1, 0) == crucible::StorageSource::of_output(crucible::OpIndex{0}, 0)
                             && output_source(hidden, 1, 1) == external(1));
    CRUCIBLE_TEST_ASSERT(kTest, output_source(plain, 1, 0) == crucible::StorageSource{}
                                    && output_source(plain, 1, 1) == crucible::StorageSource{});
    ::fixy::check::pass(kTest, "  test_result_on_a_hidden_storage_keeps_the_storage: PASSED\n");
}

// A work that reads more external storages than two times its outputs.  Each
// of the ops 0 to 65 reads 63 external storages of its own and writes one
// result, so the ops read 4,158 external storages.  Op 66 reads the first and
// the last of the results, and op 67 reads the first and the last of the
// external storages.  Each storage has one slot, and each read of it finds the
// slot and the op that wrote it.
void test_each_storage_of_a_work_with_few_outputs_has_one_slot() {
    constexpr uint32_t kReads = 63;
    constexpr uint32_t kReaders = 66;
    constexpr uint32_t kExternals = kReads * kReaders;
    constexpr uint32_t kStride = 1024;
    const auto external_at = [](uint32_t place) { return vector_at(kStride * place); };
    const auto result_at = [](uint32_t op) { return vector_at(kStride * (kExternals + op)); };

    RigOf<WorkOf<kReaders + 2, kReads + 1>> rig;
    ::fixy::FixedArray<TensorMeta, kReads> reads{};
    for (uint32_t op = 0; op < kReaders; ++op) {
        for (const ::fixy::Index<kReads> read : ::fixy::IndexRange<kReads>{}) {
            const uint32_t place = op * kReads + ::fixy::narrow<uint32_t>(read.raw()).expect("a read of an op");
            reads.set(read, external_at(place));
        }
        const ::fixy::FixedArray<TensorMeta, 1> result{result_at(op)};
        rig.work.push_op(rig.log, op, reads.view(), result.view());
    }
    const ::fixy::FixedArray<TensorMeta, 2> results{result_at(0), result_at(kReaders - 1)};
    const ::fixy::FixedArray<TensorMeta, 2> externals{external_at(0), external_at(kExternals - 1)};
    const ::fixy::FixedArray<TensorMeta, 1> joined{result_at(kReaders)};
    const ::fixy::FixedArray<TensorMeta, 1> reread{result_at(kReaders + 1)};
    rig.work.push_op(rig.log, kReaders, results.view(), joined.view());
    rig.work.push_op(rig.log, kReaders + 1, externals.view(), reread.view());
    const BuiltRegion region = rig.build();

    CRUCIBLE_TEST_ASSERT(kTest, region.slots().size() == kExternals + kReaders + 2 && "each storage has one slot");
    CRUCIBLE_TEST_ASSERT(kTest, rig.edges == 2 && "op 66 reads two results, and no other op reads a result");
    for (uint32_t op = 0; op < kReaders; ++op) {
        for (uint32_t read = 0; read < kReads; ++read) {
            const crucible::TensorSlot& slot = slot_of(region, input_slot(region, op, read));
            const bool is_read_again = (op == 0 && read == 0) || (op == kReaders - 1 && read == kReads - 1);
            CRUCIBLE_TEST_ASSERT(kTest, !producer(region, op, read).is_valid() && slot.is_external
                                            && slot.birth_op == crucible::OpIndex{0}
                                            && slot.death_op == crucible::OpIndex{is_read_again ? kReaders + 1 : op});
        }
        const crucible::TensorSlot& made = slot_of(region, output_slot(region, op, 0));
        const bool is_joined = op == 0 || op == kReaders - 1;
        CRUCIBLE_TEST_ASSERT(kTest, !made.is_external && made.birth_op == crucible::OpIndex{op}
                                        && made.death_op == crucible::OpIndex{is_joined ? kReaders : op});
    }
    for (uint32_t read = 0; read < 2; ++read) {
        const uint32_t writer = read == 0 ? 0 : kReaders - 1;
        CRUCIBLE_TEST_ASSERT(kTest, producer(region, kReaders, read) == crucible::OpIndex{writer}
                                        && input_slot(region, kReaders, read) == output_slot(region, writer, 0)
                                        && "the read of a result finds the op that wrote it");
        CRUCIBLE_TEST_ASSERT(kTest, !producer(region, kReaders + 1, read).is_valid()
                                        && input_slot(region, kReaders + 1, read)
                                               == input_slot(region, writer, read == 0 ? 0 : kReads - 1)
                                        && "a second read of an external storage finds its slot");
    }
    ::fixy::check::pass(kTest, "  test_each_storage_of_a_work_with_few_outputs_has_one_slot: PASSED\n");
}

}  // namespace

int main() {
    // The kernel classification of a build reads the global tables, which
    // start() seals.  These tests build without start(), so they seal here.
    crucible::global_schema_table.seal(kTest);
    crucible::global_ckernel_table.seal(kTest);
    test_moved_from_region_has_no_run();
    test_reused_address_keeps_the_hash();
    test_reused_address_gets_a_new_slot();
    test_view_at_an_offset_reads_its_base();
    test_return_of_the_nest_keeps_the_slot();
    test_result_of_a_nest_is_internal();
    test_swapped_outputs_give_two_hashes();
    test_external_storages_have_numbers();
    test_outputs_name_their_storage();
    test_reads_of_an_external_take_one_slot();
    test_numerics_policy_moves_the_hash();
    test_new_storage_at_a_dead_address_is_a_new_input();
    test_output_with_the_same_generation_keeps_the_slot();
    test_unknown_storage_of_another_period_is_a_new_input();
    test_each_storage_of_a_work_with_few_outputs_has_one_slot();
    test_opaque_op_holds_each_slot_born_before_it();
    test_op_with_a_tensor_left_out_holds_each_slot_born_before_it();
    test_result_on_a_hidden_storage_keeps_the_storage();
    ::fixy::check::pass(kTest, "test_build_address_reuse: ALL PASSED\n");
    return 0;
}
