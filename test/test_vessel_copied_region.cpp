// The copy of a region that a replay reads (vessel/torch/copied_region.h), against the region.
//
// One region holds an op of each kind that a copy tells apart: an op with inline scalars, an op
// with kReplayMaxTensors tensors, an op with no tensor and no scalar, a nested op, an op with a
// tail, and each op that a copy refuses.  An op with tensors and scalars follows the refused ones,
// so an op that takes a place in a run and has none moves the op after it.
//
// The test reads each record, slot, external mark, scalar, tag and list length of the copy, and
// makes sure that it is the one of the region.  The bytes of the copy are the bytes of its heads
// and of the tensors and scalars that the region has.

#include "../vessel/torch/copied_region.h"

#include <crucible/MerkleDag.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

using crucible::OpDepth;
using crucible::OpIndex;
using crucible::ScalarTailSlot;
using crucible::ScalarType2;
using crucible::SlotId;
using crucible::StorageSource;
using crucible::TailRole;
using crucible::TensorMeta;
using crucible::TraceEntry;
using crucible::vessel::replay::CopiedOps;
using crucible::vessel::replay::CopiedRegion;
using crucible::vessel::replay::kReplayMaxTensors;
using crucible::vessel::replay::OpHead;
using crucible::vessel::replay::RecordedOp;
using BoundScalar = crucible::Vigil::BoundScalar;
using Bytes = ::fixy::Quantity<::fixy::unit::Byte, std::size_t>;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The capabilities of the test.
auto g_test = ::foundation::effects::testing::test();

// The slots of the plan.  The outputs of the region have larger slots too, which have no mark.
constexpr uint32_t kPlanSlots = 40;

// The bytes of a tensor in a copy: its record, its slot and its mark.  The bytes of a scalar: its
// value and its tag.
constexpr std::size_t kTensorBytes = sizeof(TensorMeta) + sizeof(uint32_t) + sizeof(uint8_t);
constexpr std::size_t kScalarBytes = sizeof(int64_t) + sizeof(uint8_t);

// The two answers of each question of the test.
constexpr ::fixy::FixedArray<bool, 2> kNoAndYes{false, true};

// Why a copy refuses an op.
enum class Refusal : uint8_t {
    none,
    many_tensors,
    left_out,
    full_tail,
    gap,
    long_lists,
};

// The parts of one op of the region.  An op with tail values has kScalarSlots inline slots, and the
// last one holds its digest.
struct OpCase {
    uint32_t inputs = 0;
    uint32_t outputs = 0;
    uint32_t inline_scalars = 0;
    uint32_t tail_values = 0;
    uint32_t lists = 0;
    Refusal refusal = Refusal::none;
    bool is_nested = false;

    [[nodiscard]] bool is_refused() const noexcept { return refusal != Refusal::none; }
    [[nodiscard]] uint32_t num_tensors() const noexcept { return is_refused() ? 0 : inputs + outputs; }
    [[nodiscard]] uint32_t num_scalars() const noexcept {
        if (is_refused()) return 0;
        return tail_values == 0 ? inline_scalars : crucible::kScalarSlots - 1 + tail_values;
    }
};

constexpr ::fixy::FixedArray<OpCase, 12> kCases{
    OpCase{.inputs = 1, .outputs = 1, .inline_scalars = 2},
    OpCase{.inputs = kReplayMaxTensors - 1, .outputs = 1},
    OpCase{},
    OpCase{.inputs = 2, .outputs = 1, .inline_scalars = 1, .is_nested = true},
    OpCase{.inputs = 2, .outputs = 2, .inline_scalars = crucible::kScalarSlots, .tail_values = 9, .lists = 3},
    OpCase{.inputs = kReplayMaxTensors, .outputs = 1, .refusal = Refusal::many_tensors},
    OpCase{.inputs = 3, .outputs = 1, .inline_scalars = 1, .refusal = Refusal::left_out},
    OpCase{.inputs = 1,
           .outputs = 1,
           .inline_scalars = crucible::kScalarSlots,
           .tail_values = crucible::kTailValueCapacity,
           .refusal = Refusal::full_tail},
    OpCase{
        .inputs = 1, .outputs = 1, .inline_scalars = crucible::kScalarSlots, .tail_values = 3, .refusal = Refusal::gap},
    OpCase{.inputs = 1, .outputs = 1, .inline_scalars = 2, .refusal = Refusal::long_lists},
    OpCase{.inputs = 0, .outputs = 3, .inline_scalars = 4, .is_nested = true},
    OpCase{.inputs = 2, .outputs = 1, .inline_scalars = crucible::kScalarSlots},
};

[[nodiscard]] OpCase case_of(uint32_t op) noexcept { return *kCases.view().get(op).expect("a case of the region"); }

// The parts of the region, each different for each op and each position.
[[nodiscard]] TensorMeta meta_of(uint32_t op, uint32_t tensor) noexcept {
    TensorMeta meta{};
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(::fixy::widen<int64_t>(1 + op * 100 + tensor))));
    meta.dtype = crucible::ScalarType::Float;
    return meta;
}
[[nodiscard]] uint32_t slot_of(uint32_t op, uint32_t tensor) noexcept { return op * 7 + tensor; }
[[nodiscard]] bool is_external_slot(uint32_t slot) noexcept { return slot < kPlanSlots && slot % 3 == 0; }
[[nodiscard]] int64_t scalar_of(uint32_t op, uint32_t position) noexcept {
    return ::fixy::widen<int64_t>(1000 + op * 100 + position);
}
[[nodiscard]] uint32_t tag_of(uint32_t op, uint32_t position) noexcept { return (op + position) % 4; }
[[nodiscard]] uint8_t byte_of(uint32_t value) noexcept {
    return ::fixy::narrow<uint8_t>(value).expect("a small number of the test");
}
[[nodiscard]] uint8_t length_of(uint32_t list) noexcept { return byte_of(list + 2); }

// The slots of the tail of an op: its values, and then the lengths of its lists or the mark of its
// refusal.
[[nodiscard]] ::fixy::FixedList<ScalarTailSlot, crucible::kScalarTailCapacity> tail_of(uint32_t op) noexcept {
    const OpCase own = case_of(op);
    ::fixy::FixedList<ScalarTailSlot, crucible::kScalarTailCapacity> tail{};
    const auto append = [&tail](ScalarTailSlot const& slot) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, tail.append(slot).is_ok());
    };
    for (uint32_t value = 0; value < own.tail_values; ++value) {
        const uint32_t position = crucible::kScalarSlots - 1 + value;
        const uint32_t gap = own.refusal == Refusal::gap && value + 1 == own.tail_values ? 1 : 0;
        append(ScalarTailSlot{.value = scalar_of(op, position),
                              .position = byte_of(position + gap),
                              .tag = ::fixy::enum_from<ScalarType2>(byte_of(tag_of(op, position))).expect("a tag"),
                              .role = value % 2 == 0 ? TailRole::DATA : TailRole::STRUCTURAL});
    }
    for (uint32_t list = 0; list < own.lists; ++list) {
        append(ScalarTailSlot{.value = length_of(list), .position = byte_of(list), .role = TailRole::LENGTH});
    }
    if (own.refusal == Refusal::left_out) append(ScalarTailSlot{.value = 2, .role = TailRole::LEFT_OUT});
    if (own.refusal == Refusal::long_lists)
        append(ScalarTailSlot{.position = crucible::kSaturatedLengths, .role = TailRole::LENGTH});
    return tail;
}

// A run of count elements of the frame, each with the value that value_of gives for its position.
template <class T, class Fresh, class ValueOf>
[[nodiscard]] auto build_run(crucible::DagFrame<Fresh>& frame, std::size_t count, ValueOf const& value_of) noexcept {
    auto run = frame.template array<T>(g_test.alloc, count, T{});
    const ::fixy::View<T> elements = run.view();
    uint32_t position = 0;
    for (T& element : elements) {
        element = value_of(position);
        ++position;
    }
    return run;
}

// The records, the sources and the slots of count tensors of an op, from the tensor at first on.
template <class Fresh>
struct TensorRuns {
    crucible::DagFrameRun<TensorMeta, Fresh> metas;
    crucible::DagFrameRun<StorageSource, Fresh> sources;
    crucible::DagFrameRun<SlotId, Fresh> slots;

    TensorRuns(crucible::DagFrame<Fresh>& frame, uint32_t op, uint32_t first, uint32_t count) noexcept
        : metas{build_run<TensorMeta>(frame, count,
                                      [op, first](uint32_t tensor) noexcept { return meta_of(op, first + tensor); })},
          sources{build_run<StorageSource>(frame, count, [](uint32_t) noexcept { return StorageSource{}; })},
          slots{build_run<SlotId>(
              frame, count, [op, first](uint32_t tensor) noexcept { return SlotId{slot_of(op, first + tensor)}; })} {}
};

// The plan of the region: kPlanSlots slots, with the marks of is_external_slot.
template <class Fresh>
[[nodiscard]] auto build_plan(crucible::DagFrame<Fresh>& frame) noexcept {
    auto slots_run = build_run<crucible::TensorSlot>(frame, kPlanSlots, [](uint32_t position) noexcept {
        crucible::TensorSlot slot{};
        slot.slot_id = SlotId{position};
        slot.is_external = is_external_slot(position);
        return slot;
    });
    const auto plan = frame.template make<crucible::MemoryPlan>(g_test.alloc);
    frame.store(plan, &crucible::MemoryPlan::slots, slots_run);
    return plan;
}

// True for an op that the recording ran with grad mode on.
[[nodiscard]] constexpr bool has_recorded_grad_mode(uint32_t op) noexcept { return op % 2 == 0; }

// The region of kCases.
[[nodiscard]] crucible::DagRef<crucible::RegionNode> build_region(::fixy::BumpArena<crucible::DagArena>& arena,
                                                                  bool has_plan) noexcept {
    return ::foundation::core::with_arena_frame(arena, [has_plan](auto& frame) noexcept {
        const auto alloc = g_test.alloc;
        auto ops_run = crucible::make_op_run(alloc, frame, kCases.size());
        for (uint32_t index = 0; index < kCases.size(); ++index) {
            const OpCase own = case_of(index);
            const auto op = crucible::hold_op(ops_run, index);
            op->schema_hash = crucible::SchemaHash{0x100 + index};
            op->depth = own.is_nested ? OpDepth{1} : OpDepth{};
            op->grad_enabled = has_recorded_grad_mode(index);
            uint32_t tags = 0;
            for (uint32_t position = 0; position < own.inline_scalars; ++position)
                tags |= tag_of(index, position) << (crucible::kScalarTypeBits * position);
            op->scalar_kinds = crucible::ScalarSlotKinds::of(
                ::fixy::narrow<uint16_t>(tags).expect("two bits for each slot"), crucible::DataSlots{});

            TensorRuns inputs{frame, index, 0, own.inputs};
            TraceEntry::set_inputs(frame, op, inputs.metas, inputs.sources, inputs.slots);
            TensorRuns outputs{frame, index, own.inputs, own.outputs};
            TraceEntry::set_outputs(frame, op, outputs.metas, outputs.sources, outputs.slots);
            auto scalars = build_run<int64_t>(
                frame, own.inline_scalars, [index](uint32_t position) noexcept { return scalar_of(index, position); });
            TraceEntry::set_scalar_args(frame, op, scalars);
            const auto tail = tail_of(index);
            auto tail_run = build_run<ScalarTailSlot>(frame, tail.size(), [&tail](uint32_t position) noexcept {
                return *tail.view().get(position).expect("a slot of the tail");
            });
            TraceEntry::set_scalar_tail(frame, op, tail_run);
        }
        const auto region = crucible::make_region(alloc, frame, ops_run);
        if (has_plan) frame.store(region, &crucible::RegionNode::plan, build_plan(frame));
        return region.weaken();
    });
}

// The scalar that the last iteration bound: inline ones, one of a tail, one of a refused op, and
// one past the scalars of its op.  The op of each is not less than the op before it.
constexpr ::fixy::FixedArray<BoundScalar, 7> kBound{
    BoundScalar{.op = OpIndex{0}, .position = 1, .value = -1},
    BoundScalar{.op = OpIndex{3}, .position = 0, .value = -2},
    BoundScalar{.op = OpIndex{4}, .position = 2, .value = -3},
    BoundScalar{.op = OpIndex{4}, .position = 11, .value = -4},
    BoundScalar{.op = OpIndex{6}, .position = 0, .value = -5},
    BoundScalar{.op = OpIndex{10}, .position = 7, .value = -6},
    BoundScalar{.op = OpIndex{11}, .position = 4, .value = -7},
};

// The scalar of an op after the last iteration, or of the recording for has_bound false.
[[nodiscard]] int64_t expected_scalar(uint32_t op, uint32_t position, bool has_bound) noexcept {
    int64_t value = scalar_of(op, position);
    for (BoundScalar const& bound : kBound) {
        if (has_bound && bound.op.raw() == op && bound.position == position) value = bound.value;
    }
    return value;
}

// One op of the copy against its case.
void require_same_op(RecordedOp const& copied, bool has_plan, bool has_bound) noexcept {
    const uint32_t op = copied.index;
    const OpCase own = case_of(op);
    CRUCIBLE_TEST_ASSERT(kTest, copied.schema_hash == crucible::SchemaHash{0x100 + op});
    CRUCIBLE_TEST_ASSERT(kTest, (copied.is_refused != 0) == own.is_refused());
    const bool hides_tensor = own.refusal == Refusal::left_out || own.refusal == Refusal::many_tensors;
    CRUCIBLE_TEST_ASSERT(kTest, (copied.hides_tensor != 0) == hides_tensor);
    CRUCIBLE_TEST_ASSERT(kTest, copied.num_tensors() == own.num_tensors() && copied.num_scalars == own.num_scalars());
    CRUCIBLE_TEST_ASSERT(kTest, copied.metas.size() == own.num_tensors() && copied.slots.size() == own.num_tensors()
                                    && copied.external.size() == own.num_tensors());
    CRUCIBLE_TEST_ASSERT(kTest, copied.scalars.size() == own.num_scalars() && copied.tags.size() == own.num_scalars());
    CRUCIBLE_TEST_ASSERT(kTest, copied.num_lengths == (own.is_refused() ? 0 : own.lists));
    if (own.is_refused()) return;
    CRUCIBLE_TEST_ASSERT(kTest, copied.num_inputs == own.inputs && copied.num_outputs == own.outputs);
    CRUCIBLE_TEST_ASSERT(kTest, (copied.is_grad_enabled != 0) == has_recorded_grad_mode(op));
    for (uint32_t input = 0; input < own.inputs; ++input) {
        const uint32_t slot = slot_of(op, input);
        CRUCIBLE_TEST_ASSERT(kTest, input_meta_of(copied, input) == meta_of(op, input));
        CRUCIBLE_TEST_ASSERT(kTest, tensor_meta_of(copied, input) == meta_of(op, input));
        CRUCIBLE_TEST_ASSERT(kTest, input_slot_of(copied, input) == slot);
        CRUCIBLE_TEST_ASSERT(kTest, is_external_input(copied, input) == (has_plan && is_external_slot(slot)));
    }
    for (uint32_t output = 0; output < own.outputs; ++output) {
        CRUCIBLE_TEST_ASSERT(kTest, output_meta_of(copied, output) == meta_of(op, own.inputs + output));
        CRUCIBLE_TEST_ASSERT(kTest, output_slot_of(copied, output) == slot_of(op, own.inputs + output));
        CRUCIBLE_TEST_ASSERT(kTest, *copied.external.get(own.inputs + output).expect("an output of the op") == 0);
    }
    for (uint32_t position = 0; position < own.num_scalars(); ++position) {
        CRUCIBLE_TEST_ASSERT(kTest, scalar_at(copied, position) == expected_scalar(op, position, has_bound));
        CRUCIBLE_TEST_ASSERT(kTest, scalar_tag_at(copied, position) == tag_of(op, position));
    }
    for (uint32_t list = 0; list < own.lists; ++list) {
        CRUCIBLE_TEST_ASSERT(
            kTest, copied.lengths.at(::fixy::Index<crucible::kMaxTailLists>::check(list).expect("a list of the case"))
                       == length_of(list));
    }
}

// The ops of one depth of the copy: each op of the region at this depth, in order, one time.  The
// bytes are the ones of the heads, of the tensors and of the scalars.
void require_same_ops(CopiedOps const& copied, bool is_nested, bool has_plan, bool has_bound) noexcept {
    uint32_t next = 0;
    std::size_t count = 0;
    std::size_t tensors = 0;
    std::size_t scalars = 0;
    for (OpHead const& head : copied.heads()) {
        while (case_of(next).is_nested != is_nested)
            ++next;
        CRUCIBLE_TEST_ASSERT(kTest, head.index == next);
        require_same_op(copied.op_of(head), has_plan, has_bound);
        tensors += case_of(next).num_tensors();
        scalars += case_of(next).num_scalars();
        ++count;
        ++next;
    }
    for (; next < kCases.size(); ++next)
        CRUCIBLE_TEST_ASSERT(kTest, case_of(next).is_nested != is_nested);
    CRUCIBLE_TEST_ASSERT(kTest, copied.size() == count);
    const std::size_t head_bytes = ::fixy::strict_mul(count, sizeof(OpHead));
    const std::size_t tensor_bytes = ::fixy::strict_mul(tensors, kTensorBytes);
    const std::size_t scalar_bytes = ::fixy::strict_mul(scalars, kScalarBytes);
    CRUCIBLE_TEST_ASSERT(kTest, copied.byte_count()
                                    == ::fixy::ByteCount{::fixy::strict_add(
                                        head_bytes, ::fixy::strict_add(tensor_bytes, scalar_bytes))});
}

// The copy with and with no plan, and with and with no bound scalars, holds each part of the region
// and no more bytes.
void test_copy_holds_the_region() {
    for (bool const has_plan : kNoAndYes) {
        ::fixy::BumpArena<crucible::DagArena> arena =
            ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{std::size_t{1} << 16});
        const crucible::DagRef<crucible::RegionNode> region = build_region(arena, has_plan);
        for (bool const has_bound : kNoAndYes) {
            const CopiedRegion copied = crucible::vessel::replay::copy_region(
                *region, has_bound ? kBound.view() : crucible::vessel::replay::BoundScalarView{}, g_test.alloc);
            CRUCIBLE_TEST_ASSERT(kTest, copied.has_plan == has_plan);
            CRUCIBLE_TEST_ASSERT(kTest, copied.slot_count == (has_plan ? kPlanSlots : 0));
            require_same_ops(copied.ops, false, has_plan, has_bound);
            require_same_ops(copied.nested, true, has_plan, has_bound);
        }
    }
    ::fixy::check::pass(kTest, "  test_copy_holds_the_region: PASSED\n");
}

// The copy takes the requests for a gradient of another iteration, tensor by tensor, and the grad
// mode of each op.  An op with no answer keeps the ones of the recording, and the copy then says
// that not each one is known.  A refused op asks nothing.
void test_copy_takes_the_requests_of_an_iteration() {
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{std::size_t{1} << 16});
    const crucible::DagRef<crucible::RegionNode> region = build_region(arena, true);
    const auto asks_at = [](uint32_t op, uint32_t position) noexcept { return (op + position) % 2 == 1; };
    const auto has_grad_mode = [](uint32_t op) noexcept { return op % 3 == 1; };
    const auto requests_of = [&asks_at, &has_grad_mode](OpIndex op) noexcept {
        crucible::Vigil::WatchedRequests requests{
            .asking = 0, .is_known = true, .is_grad_enabled = has_grad_mode(op.raw()), .pad = {}};
        for (uint32_t position = 0; position < kReplayMaxTensors; ++position)
            requests.asking |= uint64_t{asks_at(op.raw(), position) ? 1U : 0U} << position;
        return requests;
    };
    CopiedRegion copied =
        crucible::vessel::replay::copy_region(*region, crucible::vessel::replay::BoundScalarView{}, g_test.alloc);
    const uint32_t unknown = copied.ops.heads().get(0).expect("the first op of the region")->index;
    bool is_refused_asked = false;
    const bool is_partly_known = copied.ops.take_requests([&](OpIndex op) noexcept {
        for (OpHead const& head : copied.ops.heads())
            is_refused_asked = is_refused_asked || (head.index == op.raw() && head.is_refused != 0);
        return op.raw() == unknown ? crucible::Vigil::WatchedRequests{} : requests_of(op);
    });
    CRUCIBLE_TEST_ASSERT(kTest, !is_partly_known && !is_refused_asked);
    for (const bool is_each_known : kNoAndYes) {
        if (is_each_known) CRUCIBLE_TEST_ASSERT(kTest, copied.ops.take_requests(requests_of));
        for (OpHead const& head : copied.ops.heads()) {
            const RecordedOp op = copied.ops.op_of(head);
            const bool is_known = is_each_known || head.index != unknown;
            if (head.is_refused == 0)
                CRUCIBLE_TEST_ASSERT(
                    kTest, (head.is_grad_enabled != 0)
                               == (is_known ? has_grad_mode(head.index) : has_recorded_grad_mode(head.index)));
            for (uint32_t position = 0; position < op.num_tensors(); ++position) {
                const bool is_asking = is_known && asks_at(head.index, position);
                CRUCIBLE_TEST_ASSERT(kTest, tensor_meta_of(op, position).requires_grad == is_asking);
            }
        }
    }
    ::fixy::check::pass(kTest, "  test_copy_takes_the_requests_of_an_iteration: PASSED\n");
}

// A read past the tensors or the scalars of an op ends the process, also when the run goes on with
// the parts of the next op.
void test_read_past_an_op_dies() {
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{std::size_t{1} << 16});
    const crucible::DagRef<crucible::RegionNode> region = build_region(arena, true);
    const CopiedRegion copied =
        crucible::vessel::replay::copy_region(*region, crucible::vessel::replay::BoundScalarView{}, g_test.alloc);
    const RecordedOp first = copied.ops.op_of(*copied.ops.heads().get(0).expect("the first op of the region"));
    const uint32_t tensors = first.num_tensors();
    const uint32_t scalars = first.num_scalars;
    ::fixy::check::expect_dies(
        kTest, [&first, tensors]() noexcept { static_cast<void>(tensor_meta_of(first, tensors)); },
        "a tensor below the count of the op");
    ::fixy::check::expect_dies(
        kTest, [&first, scalars]() noexcept { static_cast<void>(scalar_at(first, scalars)); },
        "a scalar below the count of the op");
    ::fixy::check::expect_dies(
        kTest, [&first, scalars]() noexcept { static_cast<void>(scalar_tag_at(first, scalars)); },
        "a scalar below the count of the op");
    ::fixy::check::pass(kTest, "  test_read_past_an_op_dies: PASSED\n");
}

}  // namespace

int main() {
    test_copy_holds_the_region();
    test_copy_takes_the_requests_of_an_iteration();
    test_read_past_an_op_dies();
    ::fixy::check::pass(kTest, "test_vessel_copied_region: ALL PASSED\n");
    return 0;
}
