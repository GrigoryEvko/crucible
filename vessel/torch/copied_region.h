#pragma once

// The copy of a region that the scan and the prepare of a replay read.
//
// Why a copy
//   A kernel can raise an error of PyTorch, and the body of a region read throws nothing.  So the
//   calls of the kernels run on a copy after the read ends, and the copy lends no part of the region.
//
// Form
//   CopiedOps holds one small head for each op (OpHead), and five runs for all ops together: the
//   record, the slot and the external mark of each tensor, and the value and the tag of each scalar.
//   A head names the first tensor and the first scalar of its op, and the count of both.  An op can
//   have kReplayMaxTensors tensors with a record of 176 bytes each, and a usual op has two or three.
//   So the bytes of a copy follow the tensors and the scalars of the region, and not the most that an
//   op can have.
//
//   A first walk of the ops makes the heads and counts the tensors and the scalars.  Each run then
//   gets its length one time, so no run grows or moves.
//
// Read of an op
//   op_of gives a RecordedOp: the head and a view of each run.  A view holds the elements of its op
//   alone, so a position past a count ends the process and never reads a different op.
//
// The header holds no PyTorch type, so a test of each build can drive it.

#include "entry_slots.h"

#include <crucible/MerkleDag.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::vessel::replay {

// The most tensors of an op that a replay copies, the inputs and the outputs
// together.  A record can hold more of them, and the copy refuses such an op
// (head_of).
inline constexpr uint32_t kReplayMaxTensors = MAX_INLINE_METAS;

// The checked position of a tensor of an op.
[[nodiscard]] inline ::fixy::Index<kReplayMaxTensors> tensor_index(uint32_t position) noexcept {
    return ::fixy::Index<kReplayMaxTensors>::check(position).expect("a tensor below the cap");
}

// The depth of an op in a region: an op of depth zero, which the replay
// calls, or a nested op, which an op of depth zero runs.
enum class OpDepth : uint8_t {
    top,
    nested,
};

// The data scalars of the last iteration of a region, in the order of its ops
// (Vigil::with_bound_scalars).
using BoundScalarView = ::fixy::View<const crucible::Vigil::BoundScalar>;

// The head of one op of a copy: its counts, and the places of its first tensor
// and of its first scalar in the runs.  lengths holds the length of each list
// of an op with two or more lists (the LENGTH scalars of its tail).
// is_refused is 1 for an op that a copy cannot hold: more tensors or scalars
// than a copy holds, a tail that can miss a scalar, or the saturated mark of
// the lengths.  Such an op has no tensor and no scalar here.  hides_tensor is 1
// for a refused op with a tensor that the copy does not name: more tensors than a
// copy holds, or a tensor with no record (TailRole::LEFT_OUT).
// index is the index of the op among the ops of the region (RefusedOp).
// is_grad_enabled is 1 for an op that ran with grad mode on.
struct OpHead {
    crucible::SchemaHash schema_hash{};
    ::fixy::FixedArray<uint8_t, crucible::kMaxTailLists> lengths{};
    uint32_t first_tensor = 0;
    uint32_t first_scalar = 0;
    uint32_t index = 0;
    uint8_t num_inputs = 0;
    uint8_t num_outputs = 0;
    uint8_t num_scalars = 0;
    uint8_t num_lengths = 0;
    uint8_t is_refused = 0;
    uint8_t hides_tensor = 0;
    uint8_t is_grad_enabled = 0;
    uint8_t pad0 = 0;
    uint32_t pad1 = 0;

    // The inputs and the outputs.
    [[nodiscard]] uint32_t num_tensors() const noexcept { return uint32_t{num_inputs} + num_outputs; }
};

// One op of a copy: its head, and its part of each run.  metas and slots hold
// the record and the slot of each tensor, the inputs first and the outputs
// after them.  external holds the mark of the plan of the slot of each input,
// and 0 for each output.  scalars and tags hold each scalar of the op in the
// order of its arguments, the inline ones and then the value scalars of its
// tail.
struct RecordedOp : OpHead {
    ::fixy::View<crucible::TensorMeta const> metas{};
    ::fixy::View<uint32_t const> slots{};
    ::fixy::View<uint8_t const> external{};
    ::fixy::View<int64_t const> scalars{};
    ::fixy::View<uint8_t const> tags{};
};

// The record of the tensor at a position of an op, which counts the inputs and
// then the outputs.
[[nodiscard]] inline crucible::TensorMeta tensor_meta_of(RecordedOp const& op, uint32_t position) noexcept {
    return *op.metas.get(position).expect("a tensor below the count of the op");
}

// The record and the slot of the input, or of the output, at a position of an
// op.
[[nodiscard]] inline crucible::TensorMeta input_meta_of(RecordedOp const& op, uint32_t position) noexcept {
    CRUCIBLE_PRE(position < op.num_inputs);
    return tensor_meta_of(op, position);
}

[[nodiscard]] inline crucible::TensorMeta output_meta_of(RecordedOp const& op, uint32_t position) noexcept {
    CRUCIBLE_PRE(position < op.num_outputs);
    return tensor_meta_of(op, op.num_inputs + position);
}

[[nodiscard]] inline uint32_t input_slot_of(RecordedOp const& op, uint32_t position) noexcept {
    CRUCIBLE_PRE(position < op.num_inputs);
    return *op.slots.get(position).expect("an input below the count of the op");
}

[[nodiscard]] inline uint32_t output_slot_of(RecordedOp const& op, uint32_t position) noexcept {
    CRUCIBLE_PRE(position < op.num_outputs);
    return *op.slots.get(op.num_inputs + position).expect("an output below the count of the op");
}

// True when the plan marks the slot of the input at a position as external.
[[nodiscard]] inline bool is_external_input(RecordedOp const& op, uint32_t position) noexcept {
    CRUCIBLE_PRE(position < op.num_inputs);
    return *op.external.get(position).expect("an input below the count of the op") != 0;
}

// The bits and the tag of the scalar at a position of an op (ScalarType2 of
// crucible/TraceRing.h).
[[nodiscard]] inline int64_t scalar_at(RecordedOp const& op, uint32_t position) noexcept {
    return *op.scalars.get(position).expect("a scalar below the count of the op");
}

[[nodiscard]] inline uint32_t scalar_tag_at(RecordedOp const& op, uint32_t position) noexcept {
    return *op.tags.get(position).expect("a scalar below the count of the op");
}

// Calls put(position, value, tag) for each scalar of op in the order of its
// arguments, and fills the count of the scalars and the list lengths of head.
// It gives false when a copy cannot rebuild them, and put can then have some of
// them.
//
// An op whose entry does not overflow holds each scalar inline, and its tail
// holds only the lengths of its lists.  An op whose entry overflows holds its
// first four scalars inline and its digest in slot 4, and its tail holds each
// scalar from the position 4 on (ScalarArgs<true> of entry_slots.h).  So a
// tail with a value scalar names an entry that overflows.
//
// The copy refuses an op with a tensor that has no record (TailRole::LEFT_OUT).
// An entry that overflows only by its inputs, and whose last slot is thus a
// digest, is such an op.  The copy refuses a tail that can miss a scalar: a tail
// with kTailValueCapacity value scalars can have left a later scalar out.  It
// refuses a gap in the positions, and the saturated mark of the lengths.
// O(kScalarSlots + kScalarTailCapacity).
template <class Put>
[[nodiscard]] bool take_scalars(crucible::TraceEntry const& op, OpHead& head, Put const& put) noexcept {
    const ::fixy::View<const crucible::ScalarTailSlot> tail = op.scalar_tail();
    uint32_t values = 0;
    for (crucible::ScalarTailSlot const& slot : tail) {
        if (slot.role == crucible::TailRole::LEFT_OUT) {
            head.hides_tensor = 1;
            return false;
        }
        if (slot.role != crucible::TailRole::LENGTH) ++values;
    }
    const uint32_t stored = op.num_scalar_args();
    if (values != 0 && (stored != crucible::kScalarSlots || values >= crucible::kTailValueCapacity)) return false;
    if (values == 0 && stored > crucible::kScalarSlots) return false;
    const uint32_t inline_count = values == 0 ? stored : crucible::kScalarSlots - 1;
    const uint32_t inline_tags = op.scalar_kinds.tags();
    uint32_t position = 0;
    for (int64_t const value : op.scalar_args()) {
        if (position == inline_count) break;
        put(position, value,
            ::fixy::narrow<uint8_t>((inline_tags >> (crucible::kScalarTypeBits * position)) & 3U)
                .expect("a tag of two bits"));
        ++position;
    }
    for (crucible::ScalarTailSlot const& slot : tail) {
        if (slot.role == crucible::TailRole::LENGTH) {
            if (slot.position == crucible::kSaturatedLengths) return false;
            head.lengths.set(::fixy::Index<crucible::kMaxTailLists>::check(head.num_lengths)
                                 .expect("a tail holds at most kMaxTailLists lengths"),
                             ::fixy::narrow<uint8_t>(slot.value).expect("a held length fits a byte"));
            ++head.num_lengths;
            continue;
        }
        if (slot.position != position) return false;
        put(position, slot.value, ::fixy::bit_cast<uint8_t>(slot.tag));
        ++position;
    }
    head.num_scalars = ::fixy::narrow<uint8_t>(position).expect("a scalar count below the cap");
    return true;
}

// The head of the op at an index of a region, with no place in the runs.
// Linear in the scalars of the op.
[[nodiscard]] inline OpHead head_of(crucible::TraceEntry const& op, std::size_t index) noexcept {
    OpHead head{.schema_hash = op.schema_hash,
                .index = ::fixy::narrow<uint32_t>(index).expect("a region holds fewer ops"),
                .is_grad_enabled = op.grad_enabled ? uint8_t{1} : uint8_t{0}};
    const bool has_room = uint32_t{op.num_inputs()} + uint32_t{op.num_outputs()} <= kReplayMaxTensors;
    if (!has_room) head.hides_tensor = 1;
    if (!has_room || !take_scalars(op, head, [](uint32_t, int64_t, uint8_t) noexcept {})) {
        return OpHead{
            .schema_hash = head.schema_hash, .index = head.index, .is_refused = 1, .hides_tensor = head.hides_tensor};
    }
    head.num_inputs = ::fixy::narrow<uint8_t>(op.num_inputs()).expect("an input count below the cap");
    head.num_outputs = ::fixy::narrow<uint8_t>(op.num_outputs()).expect("an output count below the cap");
    return head;
}

// The ops of one depth of a region, in order (the form at the top).
class CopiedOps final {
public:
    // Copies the ops of a depth.  external_slots holds the external mark of
    // each slot of the plan, and a slot past the marks has none.  Each data
    // scalar has its value of the last iteration, from bound: the region holds
    // the numbers of its recording, and the guard of the Vigil lets a Python
    // number change with no divergence.  The pins hold the Python state that the
    // verified forward read, so the plan takes the numbers of that forward too.
    // Linear in the ops and in their tensors and scalars, with six allocations.
    CopiedOps(::fixy::View<crucible::TraceEntry const> ops, OpDepth depth,
              ::fixy::HeapArray<uint8_t> const& external_slots, BoundScalarView bound,
              ::foundation::effects::Alloc alloc) noexcept
        : CopiedOps{count_heads_(ops, depth, alloc), alloc} {
        std::size_t next_bound = 0;
        for (OpHead const& head : heads_) {
            crucible::TraceEntry const& op = *ops.get(head.index).expect("a head names an op of the region");
            if (head.is_refused == 0) fill_runs_(op, head, external_slots);
            take_bound_scalars_(head, bound, next_bound);
        }
    }

    [[nodiscard]] std::size_t size() const noexcept { return heads_.size(); }

    // The heads of the ops, in order.
    [[nodiscard]] ::fixy::View<OpHead const> heads() const& noexcept { return heads_.view(); }
    void heads() const&& = delete("the heads end with the copy");

    // The op of a head of this copy.  Five windows, and no copy of a run.
    [[nodiscard]] RecordedOp op_of(OpHead const& head) const& noexcept {
        const std::size_t tensors = head.num_tensors();
        const auto run_of = [](auto const& run, std::size_t first, std::size_t count) noexcept {
            return run.view().window(first, count).expect("a head names elements of its own copy");
        };
        return RecordedOp{head,
                          run_of(metas_, head.first_tensor, tensors),
                          run_of(slots_, head.first_tensor, tensors),
                          run_of(external_, head.first_tensor, tensors),
                          run_of(scalars_, head.first_scalar, head.num_scalars),
                          run_of(tags_, head.first_scalar, head.num_scalars)};
    }
    void op_of(OpHead const&) const&& = delete("the views of an op end with the copy");

    // Gives each tensor the request for a gradient, and each op the grad mode, of another iteration
    // than the one of the recording.  requests_of(op) gives both for an op.  An op whose requests
    // are not known keeps the ones of the recording, and the result is then false.  A refused op
    // has no tensor here.  Linear in the tensors.
    template <class RequestsOf>
    [[nodiscard]] bool take_requests(RequestsOf&& requests_of) noexcept {
        bool is_each_known = true;
        for (std::size_t index = 0; index < heads_.size(); ++index) {
            OpHead head = *heads_.get(index).expect("a head below the count of the heads");
            if (head.is_refused != 0) continue;
            const crucible::Vigil::WatchedRequests requests = requests_of(crucible::OpIndex{head.index});
            is_each_known = is_each_known && requests.is_known;
            if (!requests.is_known) continue;
            head.is_grad_enabled = requests.is_grad_enabled ? uint8_t{1} : uint8_t{0};
            heads_.set(index, head);
            for (uint32_t position = 0; position < head.num_tensors(); ++position) {
                const std::size_t place = std::size_t{head.first_tensor} + position;
                crucible::TensorMeta meta = *metas_.get(place).expect("a head names elements of its own copy");
                meta.requires_grad = requests.asks_at(position);
                metas_.set(place, meta);
            }
        }
        return is_each_known;
    }

    // The bytes of the heads and of the runs.
    [[nodiscard]] ::fixy::ByteCount byte_count() const noexcept {
        std::size_t bytes = 0;
        const auto add = [&bytes]<class T>(Run<T> const& run) noexcept {
            bytes = ::fixy::strict_add(bytes, ::fixy::strict_mul(run.size(), sizeof(T)));
        };
        add(heads_);
        add(metas_);
        add(slots_);
        add(external_);
        add(scalars_);
        add(tags_);
        return ::fixy::ByteCount{bytes};
    }

private:
    // A run of the copy.  Its block ends with the copy, and no other block takes
    // its place.
    template <class T>
    using Run = ::fixy::HeapArray<T, ::fixy::WithHolder>;

    // The heads of the ops, and the tensors and the scalars of all of them.
    struct CountedHeads {
        ::fixy::HeapArray<OpHead, ::fixy::HandedOn> heads{};
        uint32_t tensors = 0;
        uint32_t scalars = 0;
    };

    // The heads of the ops of a depth, each with its places in the runs.  Linear
    // in the ops and their scalars.
    [[nodiscard]] static CountedHeads count_heads_(::fixy::View<crucible::TraceEntry const> ops, OpDepth depth,
                                                   ::foundation::effects::Alloc alloc) noexcept {
        const auto is_taken = [depth](crucible::TraceEntry const& op) noexcept {
            return op.depth.is_top() == (depth == OpDepth::top);
        };
        std::size_t count = 0;
        for (crucible::TraceEntry const& op : ops) {
            if (is_taken(op)) ++count;
        }
        // The mint makes the heads in order, so the cursor walks the ops one
        // time.
        CountedHeads counted{};
        std::size_t next = 0;
        counted.heads = ::fixy::mint_heap_array_with<OpHead>(
            alloc, ::fixy::HeapCount<OpHead>::expect_fits(count, "a region holds fewer ops"),
            [&ops, &is_taken, &tensors = counted.tensors, &scalars = counted.scalars,
             &next](std::size_t /*position*/) noexcept {
                while (!is_taken(*ops.get(next).expect("an op of the depth follows the cursor")))
                    ++next;
                OpHead head = head_of(*ops.get(next).expect("the cursor names an op of the depth"), next);
                head.first_tensor = tensors;
                head.first_scalar = scalars;
                tensors = ::fixy::strict_add(tensors, head.num_tensors());
                scalars = ::fixy::strict_add(scalars, uint32_t{head.num_scalars});
                ++next;
                return head;
            });
        return counted;
    }

    // Takes the heads, and gives each run its length.
    CopiedOps(CountedHeads counted, ::foundation::effects::Alloc alloc) noexcept
        : heads_{std::move(counted.heads)},
          metas_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<crucible::TensorMeta>::of_width(counted.tensors),
                                         crucible::TensorMeta{})},
          slots_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint32_t>::of_width(counted.tensors), uint32_t{0})},
          external_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint8_t>::of_width(counted.tensors), uint8_t{0})},
          scalars_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<int64_t>::of_width(counted.scalars), int64_t{0})},
          tags_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint8_t>::of_width(counted.scalars), uint8_t{0})} {}

    // Fills the part of each run of the op of head.  Linear in the tensors and
    // the scalars of the op.
    void fill_runs_(crucible::TraceEntry const& op, OpHead const& head,
                    ::fixy::HeapArray<uint8_t> const& external_slots) noexcept {
        std::size_t place = head.first_tensor;
        for (crucible::SlotId const slot : op.input_slot_ids()) {
            const bool is_external =
                external_slots.get(slot.raw()).is_some_and([](auto const& mark) noexcept { return *mark != 0; });
            slots_.set(place, slot.raw());
            external_.set(place, is_external ? uint8_t{1} : uint8_t{0});
            ++place;
        }
        for (crucible::SlotId const slot : op.output_slot_ids()) {
            slots_.set(place, slot.raw());
            ++place;
        }
        place = head.first_tensor;
        for (crucible::TensorMeta const& meta : op.input_metas()) {
            metas_.set(place, meta);
            ++place;
        }
        for (crucible::TensorMeta const& meta : op.output_metas()) {
            metas_.set(place, meta);
            ++place;
        }
        OpHead counted{};
        const bool is_taken = take_scalars(op, counted,
                                           [&scalars = scalars_, &tags = tags_, first = head.first_scalar](
                                               uint32_t position, int64_t value, uint8_t tag) noexcept {
                                               scalars.set(first + position, value);
                                               tags.set(first + position, tag);
                                           });
        CRUCIBLE_FATAL_INVARIANT(is_taken && counted.num_scalars == head.num_scalars);
    }

    // Puts the data scalars of the op of head into its run.  next is the cursor
    // of a walk of the ops in order.  Linear in the scalars that the cursor
    // passes.
    void take_bound_scalars_(OpHead const& head, BoundScalarView bound, std::size_t& next) noexcept {
        for (; next < bound.size(); ++next) {
            crucible::Vigil::BoundScalar const& scalar = *bound.get(next).expect("the cursor is below the count");
            if (scalar.op.raw() > head.index) return;
            if (scalar.op.raw() == head.index && scalar.position < head.num_scalars)
                scalars_.set(head.first_scalar + scalar.position, scalar.value);
        }
    }

    Run<OpHead> heads_{};
    Run<crucible::TensorMeta> metas_{};
    Run<uint32_t> slots_{};
    Run<uint8_t> external_{};
    Run<int64_t> scalars_{};
    Run<uint8_t> tags_{};
};

// The ops of depth zero of a region, in order, each nested op, in order, and
// the count of the slots of its plan.  has_plan is false for a region with no
// plan.  The prepare reads the nested ops only for the scan of the ops that a
// replay refuses (scan_refused_ops).  has_followed_requests is true after ops took
// the requests for a gradient and the grad modes of the followed forward
// (CopiedOps::take_requests).
struct CopiedRegion {
    CopiedOps ops;
    CopiedOps nested;
    uint32_t slot_count = 0;
    bool has_plan = false;
    bool has_followed_requests = false;
};

// The copy of a region with the external marks of its plan.  bound holds the
// data scalars of the last iteration (CopiedOps).  Linear in the ops of the
// region, in their records and in the slots of the plan.
[[nodiscard]] inline CopiedRegion copy_region(crucible::RegionNode const& region, BoundScalarView bound,
                                              ::foundation::effects::Alloc alloc) noexcept {
    uint32_t slot_count = 0;
    bool has_plan = false;
    ::fixy::HeapArray<uint8_t> external_slots{};
    for (const auto& plan : region.plan) {
        slot_count = plan->num_slots();
        has_plan = true;
        external_slots = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint8_t>::of_width(slot_count), uint8_t{0});
        for (crucible::TensorSlot const& slot : plan->slots.view()) {
            if (slot.is_external && slot.slot_id.raw() < slot_count) external_slots.set(slot.slot_id.raw(), uint8_t{1});
        }
    }
    return CopiedRegion{.ops = CopiedOps{region.ops.view(), OpDepth::top, external_slots, bound, alloc},
                        .nested = CopiedOps{region.ops.view(), OpDepth::nested, external_slots, bound, alloc},
                        .slot_count = slot_count,
                        .has_plan = has_plan};
}

}  // namespace crucible::vessel::replay
