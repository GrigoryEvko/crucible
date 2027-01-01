// The data address of an external slot follows the live op of each iteration.
//
// Op 0 of each iteration reads a tensor that no op of the region writes, so
// the region gives it an external slot.  The tensor is a new batch of the
// data loader in each iteration, at a new address.  The activation binds the
// slot to the address of the recording.  Each compiled dispatch of a later
// iteration then binds it to the address of the live op, so resolve_slot_address of op 0
// gives the address of the batch of that iteration.

#include "vigil_rig.h"

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>
#include "vigil_harness.h"

#include <cstddef>
#include <cstdint>

namespace test_vigil {

namespace {

using divrig::K;
using divrig::NUM_OPS;

// The family tag of the arena of the memory below.
struct[[= ::foundation::brand::arena_family_brand{}]] MemoryArena final {};

// The arena of the memory that the data addresses of the tensors point into.
// The Vigil reads an address as a key, and gives it back through resolve_slot_address,
// and never reads through it.  Each test makes its arena before its Vigil, so
// the arena outlives the Vigil, takes its memory as a run of the arena, and
// gives the View of the run to each helper.
using MemoryRuns = ::fixy::BumpArena<MemoryArena>;

[[nodiscard]] MemoryRuns make_memory_arena() {
    return ::fixy::mint_bump_arena<MemoryArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{16384});
}

// The memory of one test: a run of 16384 bytes of the arena.
[[nodiscard]] ::fixy::ArenaRun<std::byte, MemoryArena> take_memory(MemoryRuns& arena) {
    return arena.array(::foundation::effects::testing::test().alloc, 16384, std::byte{0});
}

// The offset of the batch of iteration iter, at an address of its own.
[[nodiscard]] uint32_t batch_offset(uint32_t iter) noexcept { return iter * 64; }

// The offset of the output of op op of iteration iter.
[[nodiscard]] uint32_t activation_offset(uint32_t iter, uint32_t op) noexcept { return 4096 + (iter * 16 + op) * 64; }

// A tensor of 16 floats less `first`, at element `first` of the storage at
// the offset of memory.  A tensor past the first element of its storage is
// a view.
[[nodiscard]] crucible::TensorMeta meta_at(::fixy::View<std::byte> memory, uint32_t offset, uint32_t first = 0) {
    crucible::TensorMeta meta{};
    meta.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(16 - int64_t{first})));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    meta.storage_offset = first;
    if (first != 0) meta.set_flags(crucible::meta_flags::IS_VIEW);
    meta.data_ptr =
        crucible::external_data_ptr(&*memory.get(offset + first * sizeof(float)).expect("the offset is in the memory"));
    return meta;
}

// The address of the batch of iteration iter.
[[nodiscard]] ::fixy::Option<::fixy::RunAddress> batch_address(::fixy::View<std::byte> memory, uint32_t iter) {
    return ::fixy::mint_run_address(memory, batch_offset(iter));
}

// The element of the batch that op 1 reads, when op 1 reads a view of the
// batch, or zero when op 1 reads the output of op 0.  kNestResult names the
// shape of a nest: op 0, of depth 1, writes the new result R of op 1 in
// place, as the copy_ of addmm, and op 1 reads the batch and returns R.
// kWrittenBatch names the shape of a write in place: op 0 reads and writes the
// batch, as add_, and op 1 reads the batch after it.
constexpr uint32_t kOutputOfOp0 = 0;
constexpr uint32_t kViewFirst = 4;
constexpr uint32_t kNestResult = UINT32_MAX;
constexpr uint32_t kWrittenBatch = UINT32_MAX - 1;

// Op op_idx of iteration iter.  Op 0 reads the batch of the iteration, and
// each other op reads the output of the op before it.  When op1_first is not
// zero, op 1 reads the view of the batch from element op1_first.
divrig::OpData op_reading_batch(::fixy::View<std::byte> memory, uint32_t iter, uint32_t op_idx, uint32_t op1_first) {
    divrig::OpData made;
    made.entry.schema_hash = divrig::SCHEMA[op_idx];
    made.entry.shape_hash = divrig::SHAPE[op_idx];
    made.entry.num_inputs = 1;
    made.entry.num_outputs = 1;
    made.n_metas = 2;
    if (op1_first == kNestResult && op_idx < 2) {
        const crucible::TensorMeta result = meta_at(memory, activation_offset(iter, 1));
        const crucible::TensorMeta input = op_idx == 0 ? result : meta_at(memory, batch_offset(iter));
        made.metas.set(::fixy::index<0>(), input);
        made.metas.set(::fixy::index<1>(), result);
        return made;
    }
    if (op1_first == kWrittenBatch && op_idx < 2) {
        const crucible::TensorMeta batch = meta_at(memory, batch_offset(iter));
        made.metas.set(::fixy::index<0>(), batch);
        made.metas.set(::fixy::index<1>(), op_idx == 0 ? batch : meta_at(memory, activation_offset(iter, 1)));
        return made;
    }
    const bool is_view_read = op_idx == 1 && op1_first == kViewFirst;
    const crucible::TensorMeta input = op_idx == 0  ? meta_at(memory, batch_offset(iter))
                                     : is_view_read ? meta_at(memory, batch_offset(iter), op1_first)
                                                    : meta_at(memory, activation_offset(iter, op_idx - 1));
    made.metas.set(::fixy::index<0>(), input);
    const crucible::TensorMeta output = meta_at(memory, activation_offset(iter, op_idx));
    made.metas.set(::fixy::index<1>(), output);
    return made;
}

crucible::DispatchResult dispatch(crucible::Vigil& vigil, ::fixy::View<std::byte> memory, uint32_t iter,
                                  uint32_t op_idx, uint32_t op1_first = kOutputOfOp0) {
    const divrig::OpData made = op_reading_batch(memory, iter, op_idx, op1_first);
    const crucible::OpDepth depth =
        op1_first == kNestResult && op_idx == 0 ? crucible::OpDepth{1} : crucible::OpDepth{};
    return crucible::test::dispatch_synthetic(vigil, made.entry, made.metas, made.n_metas, crucible::ScopeHash{},
                                              crucible::CallsiteHash{}, depth);
}

// Records two whole iterations and the head of a third, which publish a
// region, and aligns iteration 3 so that its op K replays.
void publish_and_align(crucible::Vigil& vigil, ::fixy::View<std::byte> memory, uint32_t op1_first) {
    using crucible::DispatchResult;
    for (uint32_t iter = 0; iter < 2; ++iter) {
        for (uint32_t op = 0; op < NUM_OPS; ++op)
            CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, op, op1_first).is_record());
    }
    for (uint32_t op = 0; op < K; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 2, op, op1_first).is_record());
    crucible::test::flush_and_wait_region_published(kTest, vigil);

    for (uint32_t op = 0; op < K; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 3, op, op1_first).is_record());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.context().is_compiled());
    for (uint32_t op = K; op < NUM_OPS; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 3, op, op1_first).is_compiled());
}

}  // namespace

void test_external_follows_the_live_op() {
    using crucible::DispatchResult;
    MemoryRuns arena = make_memory_arena();
    auto memory_run = take_memory(arena);
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<std::byte> const memory = memory_run.view();
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const auto fg = vigil.mint_producer_context();
    publish_and_align(vigil, memory, kOutputOfOp0);

    // Each later iteration reads a new batch, and the slot follows it.
    for (uint32_t iter = 4; iter < 7; ++iter) {
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, 0).is_compiled());
        CRUCIBLE_TEST_ASSERT(kTest,
                             vigil.resolve_slot_address(fg, crucible::InputPosition{0}).expect("op 0 has an input")
                                     == batch_address(memory, iter)
                                 && "the external slot holds the address of the batch of the live op");
        for (uint32_t op = 1; op < NUM_OPS; ++op)
            CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, op).is_compiled());
    }

    ::fixy::check::pass(kTest, "  test_external_follows_the_live_op: PASSED\n");
}

// Op 0 reads the batch, and op 1 reads the view of the batch from element 4.
// The two reads have one external slot, the storage of the batch, so the
// bind at each read gives the slot the address of the first byte of the
// batch, and not the data pointer of the view.
void test_views_of_an_external_bind_its_storage() {
    using crucible::DispatchResult;
    MemoryRuns arena = make_memory_arena();
    auto memory_run = take_memory(arena);
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<std::byte> const memory = memory_run.view();
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const auto fg = vigil.mint_producer_context();
    publish_and_align(vigil, memory, kViewFirst);

    for (uint32_t iter = 4; iter < 7; ++iter) {
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, 0, kViewFirst).is_compiled());
        CRUCIBLE_TEST_ASSERT(kTest,
                             vigil.resolve_slot_address(fg, crucible::InputPosition{0}).expect("op 0 has an input")
                                 == batch_address(memory, iter));
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, 1, kViewFirst).is_compiled());
        CRUCIBLE_TEST_ASSERT(kTest,
                             vigil.resolve_slot_address(fg, crucible::InputPosition{0}).expect("op 1 has an input")
                                     == batch_address(memory, iter)
                                 && "the view binds the slot to the first byte of its storage");
        for (uint32_t op = 2; op < NUM_OPS; ++op)
            CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, op, kViewFirst).is_compiled());
    }

    ::fixy::check::pass(kTest, "  test_views_of_an_external_bind_its_storage: PASSED\n");
}

// Op 0 of depth 1 reads R before any op of the region writes it, and op 1
// returns R.  R is a slot of the region, so the replay gives op 0 the bytes
// of the pool for R, and the bind of the externals does not give the slot
// the address of the live R.
void test_internal_slot_of_a_nest_keeps_its_pool_bytes() {
    using crucible::DispatchResult;
    MemoryRuns arena = make_memory_arena();
    auto memory_run = take_memory(arena);
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<std::byte> const memory = memory_run.view();
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const auto fg = vigil.mint_producer_context();
    publish_and_align(vigil, memory, kNestResult);

    for (uint32_t iter = 4; iter < 7; ++iter) {
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, 0, kNestResult).is_compiled());
        const ::fixy::Option<::fixy::RunAddress> planned =
            vigil.resolve_slot_address(fg, crucible::InputPosition{0}).expect("op 0 has an input");
        CRUCIBLE_TEST_ASSERT(kTest, planned.is_some() && "the pool holds the bytes of R");
        CRUCIBLE_TEST_ASSERT(kTest, !(planned == ::fixy::mint_run_address(memory, activation_offset(iter, 1)))
                                        && "no bind gives the internal slot of R the address of the live R");
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, 1, kNestResult).is_compiled());
        CRUCIBLE_TEST_ASSERT(kTest,
                             vigil.resolve_slot_address(fg, crucible::InputPosition{0}).expect("op 1 has an input")
                                     == batch_address(memory, iter)
                                 && "the batch is still an external slot");
        for (uint32_t op = 2; op < NUM_OPS; ++op)
            CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, op, kNestResult).is_compiled());
    }

    ::fixy::check::pass(kTest, "  test_internal_slot_of_a_nest_keeps_its_pool_bytes: PASSED\n");
}

// The door of an external address reads the plan of the region that replays.
// It takes the one external slot, the batch, and it refuses each pooled slot
// and an id outside the plan, so each pooled slot keeps its window.
void test_register_external_checks_the_plan() {
    using crucible::DispatchResult;
    using crucible::ExternalRefusal;
    using crucible::SlotId;
    MemoryRuns arena = make_memory_arena();
    auto memory_run = take_memory(arena);
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<std::byte> const memory = memory_run.view();
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const auto fg = vigil.mint_producer_context();
    publish_and_align(vigil, memory, kOutputOfOp0);

    const crucible::TensorData given{batch_address(memory, 9).expect("the batch is in the memory"),
                                     crucible::kHostDevice};
    // Whether each slot of the plan is external, read in the body that lends
    // the region, before the registrations below change the Vigil.
    const ::fixy::FixedList<bool, 64> external_slots =
        vigil.context()
            .with_active_region([](crucible::RegionNode const& region) noexcept {
                ::fixy::FixedList<bool, 64> kinds{};
                for (const crucible::TensorSlot& slot : region.plan.expect("the region has a plan")->slots.view())
                    static_cast<void>(kinds.append(slot.is_external).expect("the plan holds at most 64 slots"));
                return kinds;
            })
            .expect("the Vigil replays a region");
    // The publish and the alignment asked for no address, so the pool holds no
    // block.  The first read of an address takes it.
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.context().pool().is_backed());
    static_cast<void>(vigil.resolve_slot_address(fg, crucible::OutputPosition{0}).expect("the op has an output"));
    auto pv = vigil.context().pool().mint_backed_view(fg).expect("the read of an address backs the pool");
    uint32_t position = 0;
    uint32_t num_external = 0;
    for (const bool is_external : external_slots) {
        const SlotId sid{position};
        const ::fixy::Option<::fixy::RunAddress> planned = vigil.context().pool().slot_ptr(sid, pv);
        const ::fixy::Option<ExternalRefusal> refusal = vigil.register_external(fg, sid, given).err();
        const ::fixy::Option<::fixy::RunAddress> held = vigil.context().pool().slot_ptr(sid, pv);
        if (is_external) {
            CRUCIBLE_TEST_ASSERT(kTest, refusal.is_none() && held == ::fixy::some(given.address()));
            ++num_external;
        } else {
            CRUCIBLE_TEST_ASSERT(kTest, refusal == ::fixy::some(ExternalRefusal::PooledSlot) && held == planned);
        }
        ++position;
    }
    CRUCIBLE_TEST_ASSERT(kTest, num_external == 1 && position > num_external);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.register_external(fg, SlotId{position}, given).err()
                                    == ::fixy::some(ExternalRefusal::OutsidePlan));

    // The replay binds the batch of the live op again.
    for (uint32_t op = 0; op < NUM_OPS; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 4, op).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 5, 0).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.resolve_slot_address(fg, crucible::InputPosition{0}).expect("op 0 has an input")
                                    == batch_address(memory, 5));

    ::fixy::check::pass(kTest, "  test_register_external_checks_the_plan: PASSED\n");
}

namespace {

// A random program: the ops of one iteration, each with up to three inputs and one output.
constexpr uint32_t kRandomOps = 40;
constexpr uint32_t kMostInputs = 3;
constexpr uint32_t kMostPrograms = 20;
// The slots of its plan: one for each output, and one for each parameter.
constexpr uint32_t kMostParameters = 12;
constexpr uint32_t kMostSlots = kRandomOps + kMostParameters;

// A random number of a program, which depends on its three names alone.
[[nodiscard]] uint32_t draw(uint32_t program, uint32_t op, uint32_t name, uint32_t end) noexcept {
    const uint64_t word = ::foundation::reflect::fmix64((uint64_t{program} << 40) + (uint64_t{op} << 8) + name + 1);
    return ::fixy::wrapping_narrow<uint32_t>(word % end);
}

// The tensor at element `first` of the storage with the number `storage`.  The number zero
// is no storage.
[[nodiscard]] crucible::TensorMeta tensor_of(uint64_t storage, uint32_t first) {
    crucible::TensorMeta meta{};
    meta.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(16 - int64_t{first})));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    meta.storage_offset = first;
    if (first != 0) meta.set_flags(crucible::meta_flags::IS_VIEW);
    meta.data_ptr =
        crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{storage * 0x10000 + first * sizeof(float)});
    return meta;
}

// The number of the storage of a parameter in iteration iter.  Each iteration has its own
// storages, as a program that allocates its parameters again, so a storage of an earlier
// iteration shows.  No output has such a number.
[[nodiscard]] uint64_t parameter_storage(uint32_t iter, uint32_t parameter) noexcept {
    return 0x4000 + uint64_t{iter} * kMostParameters + parameter;
}

// Op op_idx of iteration iter of a program.  Each input is a parameter, whole or as a view, or
// the output of an earlier op.  An op can read one tensor two times.  The first program has no
// parameter, so its first op has no input.
struct RandomOp {
    crucible::TraceRing::Entry entry{};
    ::fixy::FixedArray<crucible::TensorMeta, kMostInputs + 1> metas{};
    uint32_t count = 0;
};
[[nodiscard]] RandomOp make_random_op(uint32_t program, uint32_t iter, uint32_t op_idx) {
    const uint32_t num_parameters = program % (kMostParameters + 1);
    const uint32_t num_inputs = num_parameters == 0 && op_idx == 0 ? 0 : 1 + draw(program, op_idx, 0, kMostInputs);
    const uint64_t first_output = kMostParameters + 1 + uint64_t{iter} * kRandomOps;
    RandomOp made{};
    const auto append = [&made](crucible::TensorMeta const& meta) noexcept {
        made.metas.set(::fixy::Index<kMostInputs + 1>::check(made.count).expect("an op has at most three inputs"),
                       meta);
        ++made.count;
    };
    for (uint32_t input = 0; input < num_inputs; ++input) {
        const bool is_parameter = op_idx == 0 || (num_parameters != 0 && draw(program, op_idx, 10 + input, 2) == 0);
        const uint32_t view_first = draw(program, op_idx, 20 + input, 3) * 4;
        append(is_parameter
                   ? tensor_of(parameter_storage(iter, draw(program, op_idx, 30 + input, num_parameters)), view_first)
                   : tensor_of(first_output + draw(program, op_idx, 40 + input, op_idx), 0));
    }
    append(tensor_of(first_output + op_idx, 0));
    made.entry.schema_hash = crucible::SchemaHash{0x9000 + op_idx};
    made.entry.shape_hash = crucible::ShapeHash{0xa000 + op_idx};
    made.entry.num_inputs = ::fixy::wrapping_narrow<uint16_t>(num_inputs);
    made.entry.num_outputs = 1;
    return made;
}

crucible::DispatchResult dispatch_random(crucible::Vigil& vigil, uint32_t program, uint32_t iter, uint32_t op_idx) {
    const RandomOp made = make_random_op(program, iter, op_idx);
    return crucible::test::dispatch_synthetic(vigil, made.entry, made.metas, made.count);
}

// The first read of each slot of the region at op `start` or after it, by a search for each
// slot: the first input in the order of the ops that names the slot.  A pooled slot has none.
struct FirstRead {
    uint32_t op = 0;
    uint32_t input = 0;
    bool is_found = false;
};
using FirstReads = ::fixy::FixedList<FirstRead, kMostSlots>;
[[nodiscard]] FirstReads search_first_reads(crucible::RegionNode const& region, uint32_t start) noexcept {
    FirstReads reads{};
    uint32_t position = 0;
    for (const crucible::TensorSlot& slot : region.plan.expect("the region has a plan")->slots.view()) {
        FirstRead read{};
        for (uint32_t op = start; op < region.num_ops() && slot.is_external && !read.is_found; ++op) {
            uint32_t input = 0;
            for (const crucible::SlotId slot_id : region.op_at(op).input_slot_ids()) {
                if (slot_id == crucible::SlotId{position} && !read.is_found)
                    read = FirstRead{.op = op, .input = input, .is_found = true};
                ++input;
            }
        }
        static_cast<void>(reads.append(read).expect("the plan holds at most a slot for each tensor"));
        ++position;
    }
    return reads;
}

// The storage of a read in iteration iter of a program.
[[nodiscard]] ::fixy::Option<crucible::TensorData> storage_of(uint32_t program, uint32_t iter, FirstRead const& read) {
    const RandomOp made = make_random_op(program, iter, read.op);
    return crucible::storage_address(
        made.metas.at(::fixy::Index<kMostInputs + 1>::check(read.input).expect("an op has at most three inputs")));
}

// Records two iterations and the head of a third, which publish a region, and aligns
// iteration 3, so its op K replays.  The replay passed the ops before it.
void align_random(crucible::Vigil& vigil, uint32_t program) {
    for (uint32_t op = 0; op < 2 * kRandomOps + K; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch_random(vigil, program, op / kRandomOps, op % kRandomOps).is_record());
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    for (uint32_t op = 0; op < K; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch_random(vigil, program, 3, op).is_record());
}

// The first read of each slot of the region that replays, at op `start` or after it.
[[nodiscard]] FirstReads first_reads_of(crucible::Vigil& vigil, uint32_t start) {
    return vigil.context()
        .with_active_region(
            [start](crucible::RegionNode const& region) noexcept { return search_first_reads(region, start); })
        .expect("the Vigil replays a region");
}

// True when each slot with a read up to op `last` holds its storage of iteration iter, and
// each other slot holds none.  reads holds the first read of each slot in the iteration.
[[nodiscard]] bool holds_only_live_storages(crucible::Vigil& vigil, uint32_t program, uint32_t iter,
                                            FirstReads const& reads, uint32_t last) {
    const auto fg = vigil.mint_producer_context();
    uint32_t position = 0;
    for (const FirstRead& read : reads) {
        const ::fixy::Option<crucible::TensorData> held = vigil.read_external_data(fg, crucible::SlotId{position});
        const bool is_read = read.is_found && read.op <= last;
        if (is_read ? !(held == storage_of(program, iter, read)) : held.is_some()) return false;
        ++position;
    }
    return true;
}

// The op that the replay of op_reading_batch gets with no address in its input, as a tensor
// whose storage the program resized to zero.
crucible::DispatchResult dispatch_with_no_address(crucible::Vigil& vigil, ::fixy::View<std::byte> memory, uint32_t iter,
                                                  uint32_t op_idx, uint32_t op1_first) {
    divrig::OpData made = op_reading_batch(memory, iter, op_idx, op1_first);
    made.metas.update(::fixy::index<0>(), [](crucible::TensorMeta& input) noexcept { input.data_ptr = ::fixy::none; });
    return crucible::test::dispatch_synthetic(vigil, made.entry, made.metas, made.n_metas);
}

// The address of input 0 of the last op that replayed.
[[nodiscard]] ::fixy::Option<::fixy::RunAddress> input_address(crucible::Vigil& vigil) {
    return vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::InputPosition{0})
        .expect("the op has an input");
}

// Replays iteration iter from op `first` to its last op.
void replay_to_the_end(crucible::Vigil& vigil, ::fixy::View<std::byte> memory, uint32_t iter, uint32_t first,
                       uint32_t op1_first) {
    for (uint32_t op = first; op < NUM_OPS; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, iter, op, op1_first).is_compiled());
}

}  // namespace

// The guard word of an op folds no address, so an op whose input lost its storage still
// matches.  The slot then holds no storage, and not the one of the iteration before, which
// the program gave back.
void test_an_input_with_no_address_empties_its_slot() {
    MemoryRuns arena = make_memory_arena();
    auto memory_run = take_memory(arena);
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<std::byte> const memory = memory_run.view();
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    publish_and_align(vigil, memory, kOutputOfOp0);
    replay_to_the_end(vigil, memory, 4, 0, kOutputOfOp0);

    CRUCIBLE_TEST_ASSERT(kTest, dispatch_with_no_address(vigil, memory, 5, 0, kOutputOfOp0).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, input_address(vigil).is_none() && "the slot holds no address of iteration 4");
    replay_to_the_end(vigil, memory, 5, 1, kOutputOfOp0);

    // The next tensor with a storage fills the slot again.
    CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 6, 0).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, input_address(vigil) == batch_address(memory, 6));
    ::fixy::check::pass(kTest, "  test_an_input_with_no_address_empties_its_slot: PASSED\n");
}

// Op 0 and op 1 read one storage.  When the program gives it back between the two, op 1 empties
// the slot that op 0 filled.
void test_a_second_reader_with_no_address_empties_the_slot() {
    MemoryRuns arena = make_memory_arena();
    auto memory_run = take_memory(arena);
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<std::byte> const memory = memory_run.view();
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    publish_and_align(vigil, memory, kViewFirst);

    CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 4, 0, kViewFirst).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, input_address(vigil) == batch_address(memory, 4));
    CRUCIBLE_TEST_ASSERT(kTest, dispatch_with_no_address(vigil, memory, 4, 1, kViewFirst).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, input_address(vigil).is_none() && "the slot holds no address of op 0");
    ::fixy::check::pass(kTest, "  test_a_second_reader_with_no_address_empties_the_slot: PASSED\n");
}

// Op 0 writes the batch in place, and op 1 reads the result.  The slot of op 1 is the
// external slot of the batch, and op 0 produced the value in it.  When the program gave back the
// storage in between, the bind of op 1 empties the slot.  When op 1 reads another storage, it
// does not read what op 0 wrote, as the region says, so the replay diverges there.
void test_a_reader_of_a_written_external_binds_its_slot() {
    MemoryRuns arena = make_memory_arena();
    auto memory_run = take_memory(arena);
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<std::byte> const memory = memory_run.view();
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    publish_and_align(vigil, memory, kWrittenBatch);
    replay_to_the_end(vigil, memory, 4, 0, kWrittenBatch);

    CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 5, 0, kWrittenBatch).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, input_address(vigil) == batch_address(memory, 5));
    CRUCIBLE_TEST_ASSERT(kTest, dispatch_with_no_address(vigil, memory, 5, 1, kWrittenBatch).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, input_address(vigil).is_none() && "the slot holds no address of op 0");
    replay_to_the_end(vigil, memory, 5, 2, kWrittenBatch);

    // Op 1 of this iteration reads the batch of the next one, and not the one that op 0 wrote.
    CRUCIBLE_TEST_ASSERT(kTest, dispatch(vigil, memory, 6, 0, kWrittenBatch).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !dispatch(vigil, memory, 7, 1, kWrittenBatch).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 1 && !vigil.is_compiled());
    ::fixy::check::pass(kTest, "  test_a_reader_of_a_written_external_binds_its_slot: PASSED\n");
}

// A region that starts in the middle of an iteration passes its first ops, and no live op
// binds their slots.  Such a slot holds no storage, and not the one of the recording, until a
// later op of the iteration reads it.  The parameters have new storages in each iteration.
void test_a_start_in_the_middle_gives_no_recorded_storage() {
    uint32_t num_passed = 0;
    uint32_t num_current = 0;
    uint32_t num_bound = 0;
    for (uint32_t program = 0; program < kMostPrograms; ++program) {
        crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        align_random(vigil, program);
        const FirstReads all_reads = first_reads_of(vigil, 0);
        const FirstReads later_reads = first_reads_of(vigil, K);
        for (const FirstRead& read : all_reads) {
            num_passed += read.is_found && read.op < K ? 1U : 0U;
            // The last op that the replay passed is the current op, and no live op bound it.
            if (read.is_found && read.op == K - 1 && read.input == 0) {
                CRUCIBLE_TEST_ASSERT(kTest, input_address(vigil).is_none());
                ++num_current;
            }
        }
        CRUCIBLE_TEST_ASSERT(kTest, holds_only_live_storages(vigil, program, 3, later_reads, K - 1));
        for (uint32_t op = K; op < kRandomOps; ++op) {
            CRUCIBLE_TEST_ASSERT(kTest, dispatch_random(vigil, program, 3, op).is_compiled());
            CRUCIBLE_TEST_ASSERT(kTest, holds_only_live_storages(vigil, program, 3, later_reads, op));
        }
        for (const FirstRead& read : later_reads)
            num_bound += read.is_found ? 1U : 0U;
    }
    CRUCIBLE_TEST_ASSERT(kTest, num_passed > kMostPrograms && num_current != 0 && num_bound > kMostPrograms);
    ::fixy::check::pass(kTest, "  test_a_start_in_the_middle_gives_no_recorded_storage: PASSED ({} passed, {} bound)\n",
                        num_passed, num_bound);
}

// A new iteration starts with no storage in a slot, until an op of the iteration reads it.  So
// a caller between two ops never gets the storage of the iteration before.  After the last op,
// each slot holds the storage of the whole iteration.
void test_an_external_waits_for_its_reader_in_each_iteration() {
    uint32_t num_externals = 0;
    uint32_t num_second_inputs = 0;
    for (uint32_t program = 0; program < kMostPrograms; ++program) {
        crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        align_random(vigil, program);
        for (uint32_t op = K; op < kRandomOps; ++op)
            CRUCIBLE_TEST_ASSERT(kTest, dispatch_random(vigil, program, 3, op).is_compiled());
        const FirstReads reads = first_reads_of(vigil, 0);
        for (uint32_t iter = 4; iter < 6; ++iter) {
            for (uint32_t op = 0; op < kRandomOps; ++op) {
                CRUCIBLE_TEST_ASSERT(kTest, dispatch_random(vigil, program, iter, op).is_compiled());
                CRUCIBLE_TEST_ASSERT(kTest, holds_only_live_storages(vigil, program, iter, reads, op));
            }
        }
        for (const FirstRead& read : reads) {
            num_externals += read.is_found ? 1U : 0U;
            num_second_inputs += read.input != 0 ? 1U : 0U;
        }
        CRUCIBLE_TEST_ASSERT(kTest, program != 0 || num_externals == 0);
    }
    CRUCIBLE_TEST_ASSERT(kTest, num_externals > kMostPrograms && num_second_inputs > kMostPrograms);
    ::fixy::check::pass(kTest,
                        "  test_an_external_waits_for_its_reader_in_each_iteration: PASSED ({} externals, {} after "
                        "input 0)\n",
                        num_externals, num_second_inputs);
}

}  // namespace test_vigil
