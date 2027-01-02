#pragma once

#include <crucible/CKernelId.h>
#include <crucible/DagArena.h>
#include <crucible/DimHash.h>
#include <crucible/NumericalRecipe.h>
#include <crucible/OpFlags.h>
#include <crucible/ScalarTail.h>
#include <crucible/StorageNbytes.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Protocol.h>
#include <fixy/Refined.h>
#include <foundation/Brand.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/FieldPairs.h>
#include <foundation/core/Oracle.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>

#include <array>
#include <bit>
#include <cstdlib>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>

namespace crucible {

[[nodiscard]] constexpr ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>
compute_storage_nbytes_det(ExternalTensorMeta meta);

// The grant tag of the DetSafe key of the `_det` door of the span.
struct MerkleDagDetGrant final {};

}  // namespace crucible

// The grant of the DetSafe key of this header (the keys of fixy/Bands.h).  Its
// member is private, and its friend is compute_storage_nbytes_det, whose span
// is a function of the descriptor alone.  No object of the class exists.
template <>
struct fixy::DetSafeKeyGrant<crucible::MerkleDagDetGrant> final
    : ::foundation::NoObject<DetSafeKeyGrant<crucible::MerkleDagDetGrant>> {
private:
    friend constexpr auto ::crucible::compute_storage_nbytes_det(::crucible::ExternalTensorMeta meta)
        -> ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>;

    [[nodiscard]] static constexpr DetSafeKey make_() noexcept { return DetSafeKey{}; }
};

namespace crucible {

// A compiled kernel of a region.  It holds no state until the compute path
// gives it its content, and the owner reviews that content with the IR.  The
// class is complete and has no member, so a walk that reads the parts of a
// type, such as the store check of a frame door, reads that it holds nothing.
struct CompiledKernel final {};

// A share of the arena of a compiled kernel, with the kernel (crucible/DagArena.h).  The
// arena of the kernel is open while the share lives.
using KernelShare = ::fixy::ArenaKept<CompiledKernel const, KernelArena>;

// A compiled kernel that an owner of a share lends.  A reader only reads it.
using KernelRef = ::fixy::Ref<CompiledKernel const, KernelArena>;

// The transfer facts of a compiled kernel (the opaque types of
// foundation/Transfer.h).  The check file of this header asserts that the
// definition holds the statement, with holds_its_statement.  A test of the
// check file of foundation/Transfer.h pins that a definition whose walk
// refuses its statement fails that assertion.
namespace transfer_facts {
// A compiled kernel does not change after its compile, so two threads can
// read one at the same time.
inline constexpr ::foundation::transfer::opaque_facts compiled_kernel{.type = ^^CompiledKernel, .is_shareable = true};
inline constexpr ::foundation::transfer::opaque_seal seal{.count = 1};
}  // namespace transfer_facts

// One slot of a memory plan.  The byte codec of the Protocol family writes
// its 40 bytes in the image of a region: each field in declaration order,
// with each pad byte zero.
struct[[= ::fixy::derive_protocol{}]] TensorSlot {
    uint64_t offset_bytes = 0;
    uint64_t nbytes = 0;
    OpIndex birth_op;
    OpIndex death_op;
    ScalarType dtype = ScalarType::Undefined;
    DeviceType device_type = DeviceType::CPU;
    int8_t device_idx = -1;
    Layout layout = Layout::Strided;
    bool is_external = false;
    [[= ::fixy::pad_part{}]] ::foundation::core::FixedArray<uint8_t, 3> pad{};
    SlotId slot_id;
    [[= ::fixy::pad_part{}]] ::foundation::core::FixedArray<uint8_t, 4> pad2{};
};

// External slots keep the allocations they already have: they are counted in
// num_external and are not placed in the pool.  The slots are in the arena of
// the plan, and the plan only borrows them as a run slot of a frame.
struct MemoryPlan {
    // The slots of the plan.  frame.store fills the slot, so a plan with
    // slots lives in the arena of its slots.  A plan does not copy or move.  The
    // run is an address of this process, so the slot is a local part: the writer of
    // an image writes the count of the slots and each slot.
    [[= ::fixy::local_part{}]] ::foundation::core::FrameRunSlot<TensorSlot const, DagArena> slots{};
    uint64_t pool_bytes = 0;
    uint32_t num_external = 0;

    DeviceType device_type = DeviceType::CPU;
    int8_t device_idx = -1;
    [[= ::fixy::pad_part{}]] ::foundation::core::FixedArray<uint8_t, 2> pad0{};
    uint64_t device_capability = 0;

    int32_t rank = -1;  // -1 when not distributed
    int32_t world_size = 0;  // 0 when not distributed

    // The count of slots.  The pool allocator takes at most kMaxNumSlots
    // slots, so a count that does not fit 32 bits ends the process.
    [[nodiscard]] uint32_t num_slots() const noexcept {
        const size_t count = slots.size();
        CRUCIBLE_PRE(count <= ::fixy::max_of<uint32_t>);
        return static_cast<uint32_t>(count);
    }
};

// The memory plan of a region, or no plan, as the region reads it.  The plan
// is in a DAG arena, and the link only borrows it with the brand of the arena.
// A region only reads its plan, so the link refers to a const plan.  The empty
// link is the null pointer, so a link takes eight bytes.
using PlanLink = ::fixy::Option<::fixy::Ref<MemoryPlan const, DagArena>>;

// The slot of the plan of a region: a link slot of a frame, so only
// frame.store fills it, with the region and a plan of one frame.  An empty
// slot is a region with no plan, and option() gives the PlanLink of a read.
using PlanSlot = ::foundation::core::FrameLink<MemoryPlan const, DagArena>;

// True when the byte ranges of the slots live at op `op` are pairwise
// disjoint.  Only the simultaneously-live set is checked: two slots whose
// live ranges do not intersect may share an offset, which is the reuse the
// planner exists to produce.  External slots keep their own allocations, so
// their offset_bytes carries no pool meaning and they are skipped.
// A live set larger than MaxLive, or an interval whose endpoint sum
// overflows, returns false — neither case can support a disjointness claim.
template <std::size_t MaxLive>
[[nodiscard]] constexpr bool live_intervals_disjoint_at(::fixy::View<const TensorSlot> slots, OpIndex op) noexcept {
    using SlotBytes = ::foundation::decide::Interval<std::uint64_t>;
    ::fixy::FixedList<SlotBytes, MaxLive> live{};
    const std::uint32_t t = op.raw();
    for (TensorSlot const& s : slots) {
        if (s.is_external) continue;
        const std::uint32_t birth = s.birth_op.raw();
        const std::uint32_t death = s.death_op.raw();
        if (birth <= t && t <= death) {
            if (!::foundation::decide::no_overflow_sum(s.offset_bytes, s.nbytes)) return false;
            const bool is_full = live.append(SlotBytes{.lo = s.offset_bytes, .hi = s.offset_bytes + s.nbytes}).is_err();
            if (is_full) return false;
        }
    }
    return ::foundation::decide::intervals_pairwise_disjoint(live.view());
}

// The storage span is the sum of the per-dimension extents, not the largest
// of them: sizes [3,4] with strides [4,1] span (2*4)+(3*1)+1 = 12 elements.
// A negative stride puts an extent below the base pointer, so the minimum
// and maximum offsets accumulate separately.
//
// Any overflow in the chain saturates to UINT64_MAX with the clamped flag
// set, so a caller cannot mistake a saturated result for a real byte count
// of 2^64-1.
//
// The algorithm lives in StorageNbytes.h, once, and this is the public name
// for it.  The differential fuzzer compares the scalar form of that header
// with its vector form, and this name forwards to the scalar form.  So the
// form that the runtime calls is a form that the fuzzer compares.
//
// The rank of a descriptor is a TensorRank, which only a checked count of at
// most kMaxTensorNDim builds, so the type holds the bound of each loop of the
// reference, and the descriptor is read only through the validator of the
// reference.
[[nodiscard]] constexpr ::fixy::Saturated<uint64_t> compute_storage_nbytes(ExternalTensorMeta meta) {
    return detail::compute_storage_nbytes_scalar(std::move(meta));
}

[[nodiscard]] constexpr ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>
compute_storage_nbytes_det(ExternalTensorMeta meta) {
    return ::fixy::mint_band<::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>>(
        ::fixy::DetSafeKeyGrant<MerkleDagDetGrant>::make_(), compute_storage_nbytes(std::move(meta)));
}

// The frame of one DAG arena, and an object and a run that it makes, with the
// scope brand Fresh of the call site of its door (foundation/core/ArenaFrame.h).
// Each builder below takes the frame, so each node that it makes is in the
// arena of the frame.  weaken() of an object or a run gives its DagRef or its
// run of the arena family.
template <class Fresh>
using DagFrame = ::foundation::core::ArenaFrame<DagArena, Fresh>;
template <class T, class Fresh>
using DagFrameRef = ::foundation::core::FrameRef<T, DagArena, Fresh>;
template <class T, class Fresh>
using DagFrameRun = ::foundation::core::FrameRun<T, DagArena, Fresh>;

// The record of one op.  Its arrays are runs of a DAG arena, and the entry
// only borrows them.  The arrays are a run-set slot of a frame
// (foundation/core/ArenaFrame.h).  Only a store of the frame of the op fills
// the slot, with runs of the same frame, so the arrays are in the arena of the
// op.  Three counts give their lengths: the inputs, the outputs and the
// scalar arguments.  One door sets each count together with each array of
// that count, so each array holds its count, and no array is absent at a
// count above zero.  An op does not copy or move.
struct TraceEntry {
    SchemaHash schema_hash;
    ShapeHash shape_hash;
    ScopeHash scope_hash;
    CallsiteHash callsite_hash;

private:
    // The slot of each count, and the index of each array.  The slot ids
    // come first, because the replay reads them for each op.
    static constexpr std::size_t kInputCount = 0;
    static constexpr std::size_t kOutputCount = 1;
    static constexpr std::size_t kScalarCount = 2;
    static constexpr std::size_t kTailCount = 3;
    static constexpr std::size_t kOutputSlotIds = 0;
    static constexpr std::size_t kInputSlotIds = 1;
    static constexpr std::size_t kInputSources = 2;
    static constexpr std::size_t kInputMetas = 3;
    static constexpr std::size_t kOutputMetas = 4;
    static constexpr std::size_t kScalarArgs = 5;
    static constexpr std::size_t kScalarTail = 6;
    static constexpr std::size_t kOutputSources = 7;

    // The members after this one take the bytes of pad at its end.
    //
    // An entry only reads its arrays, so each run holds const elements.  The
    // slot takes only runs of the frame of the op, and its type names the
    // family of the DAG arenas.  The runs are addresses of this process, so the
    // slot is a local part: the writer of an image writes the counts and the
    // elements of the runs, and not the slot.
    [[no_unique_address]][[= ::fixy::local_part{}]] ::foundation::core::FrameRunSetSlot<
        uint16_t, DagArena, ::fixy::RunOf<SlotId const, kOutputCount>, ::fixy::RunOf<SlotId const, kInputCount>,
        ::fixy::RunOf<StorageSource const, kInputCount>, ::fixy::RunOf<TensorMeta const, kInputCount>,
        ::fixy::RunOf<TensorMeta const, kOutputCount>, ::fixy::RunOf<int64_t const, kScalarCount>,
        ::fixy::RunOf<ScalarTailSlot const, kTailCount>, ::fixy::RunOf<StorageSource const, kOutputCount>> arrays_{};

public:
    // The fields of an op that the content hash of a region leaves out, each with its
    // reason (OpHashFacts).
    struct HashRule;

    // The fields of an op that the compare of two iterations does not take from the class
    // (crucible/RegionBase.h).
    struct IterationRule;

    bool grad_enabled = false;

    // The inference mode, the mutability (an op in place or with an out=
    // argument), the phase of the training step and the torch function mode.
    StoredOpFlags flags{};

    // Stays OPAQUE until a schema-to-kernel mapping is registered for
    // schema_hash.
    CKernelId kernel_id = CKernelId::OPAQUE;
    [[= ::fixy::pad_part{}]] uint8_t pad0 = 0;

    // The nesting depth of the op.  A lowering takes only the ops of depth
    // zero, because each op of a larger depth runs inside one of them.
    OpDepth depth{};

    // The tag of each scalar argument (ScalarType2 of TraceRing.h) and the
    // data slots (ScalarRole of Types.h).  The bits of a slot past the count
    // are zero.  The tag tells the integer 1 from the double 4.9e-324, whose
    // bits are the same.
    ScalarSlotKinds scalar_kinds{};

    // The counts.
    [[nodiscard]] uint16_t num_inputs() const noexcept { return arrays_.count<kInputCount>(); }
    [[nodiscard]] uint16_t num_outputs() const noexcept { return arrays_.count<kOutputCount>(); }
    [[nodiscard]] uint16_t num_scalar_args() const noexcept { return arrays_.count<kScalarCount>(); }
    [[nodiscard]] uint16_t num_tail_scalars() const noexcept { return arrays_.count<kTailCount>(); }

    // The tail of the op (crucible/ScalarTail.h): each data scalar past the
    // inline slots, with its position and its tag, in the order of the
    // arguments.  The replay binds the value of each.
    [[nodiscard]] ::fixy::View<const ScalarTailSlot> scalar_tail() const noexcept {
        return arrays_.view<kScalarTail>();
    }

    // The arrays.  Each array holds the count of its kind.
    [[nodiscard]] ::fixy::View<const TensorMeta> input_metas() const noexcept { return arrays_.view<kInputMetas>(); }
    [[nodiscard]] ::fixy::View<const TensorMeta> output_metas() const noexcept { return arrays_.view<kOutputMetas>(); }
    [[nodiscard]] ::fixy::View<const int64_t> scalar_args() const noexcept { return arrays_.view<kScalarArgs>(); }
    // The source of each input: an output of an earlier op, or an external
    // storage of the region.
    [[nodiscard]] ::fixy::View<const StorageSource> input_sources() const noexcept {
        return arrays_.view<kInputSources>();
    }
    [[nodiscard]] ::fixy::View<const SlotId> input_slot_ids() const noexcept { return arrays_.view<kInputSlotIds>(); }
    [[nodiscard]] ::fixy::View<const SlotId> output_slot_ids() const noexcept { return arrays_.view<kOutputSlotIds>(); }
    // The source of the storage of each output before the op: none for a storage
    // that the op made.  An op that writes in place or gives a view has the
    // source of its input.  An output on the storage of an earlier output of the
    // same op names that output.
    [[nodiscard]] ::fixy::View<const StorageSource> output_sources() const noexcept {
        return arrays_.view<kOutputSources>();
    }

    // The index of each array of an op in one record, in the order of its set: the slots
    // of the outputs, the slots, the sources and the metadata of the inputs, the
    // metadata of the outputs, the scalars, the tail, and the sources of the outputs.  A
    // code that must read each array binds the record by names, and it reads each array
    // with run(name).  So an array that a person adds to the entry stops the build
    // there.
    [[nodiscard]] static consteval auto run_indexes() noexcept { return decltype(arrays_)::indexes(); }

    // The array at an index of run_indexes().  It holds the count of its kind.
    template <std::size_t Run>
    [[nodiscard]] auto run(::fixy::StaticIndex<Run> /*index*/) const noexcept {
        return arrays_.view<Run>();
    }

    // The inputs of the op that op holds: the metadata, the source and the
    // slot of each input.  The op and each run are of the frame.  The three
    // runs hold one count of at most 65535, or the process ends.  A new op has
    // no inputs.  This door and the three after it give an empty object that names
    // the arrays that they filled, for require_each_run.
    template <class Fresh, class Holder>
        requires ::foundation::core::FrameHolder<Holder, DagArena, Fresh>
    static auto set_inputs(DagFrame<Fresh>& frame, Holder const& op,
                           std::type_identity_t<DagFrameRun<TensorMeta const, Fresh>> metas,
                           std::type_identity_t<DagFrameRun<StorageSource const, Fresh>> sources,
                           std::type_identity_t<DagFrameRun<SlotId const, Fresh>> slot_ids) noexcept {
        return frame.template store_runs<kInputCount, kInputMetas, kInputSources, kInputSlotIds>(
            op, &TraceEntry::arrays_, metas, sources, slot_ids);
    }

    // The outputs of the op that op holds: the metadata, the source and the
    // slot of each output.  The op and each run are of the frame.  The three
    // runs hold one count of at most 65535, or the process ends.
    template <class Fresh, class Holder>
        requires ::foundation::core::FrameHolder<Holder, DagArena, Fresh>
    static auto set_outputs(DagFrame<Fresh>& frame, Holder const& op,
                            std::type_identity_t<DagFrameRun<TensorMeta const, Fresh>> metas,
                            std::type_identity_t<DagFrameRun<StorageSource const, Fresh>> sources,
                            std::type_identity_t<DagFrameRun<SlotId const, Fresh>> slot_ids) noexcept {
        return frame.template store_runs<kOutputCount, kOutputMetas, kOutputSources, kOutputSlotIds>(
            op, &TraceEntry::arrays_, metas, sources, slot_ids);
    }

    // The scalar arguments of the op that op holds.  The op and the run are
    // of the frame.  The run holds at most 65535 scalars, or the process ends.
    template <class Fresh, class Holder>
        requires ::foundation::core::FrameHolder<Holder, DagArena, Fresh>
    static auto set_scalar_args(DagFrame<Fresh>& frame, Holder const& op,
                                std::type_identity_t<DagFrameRun<int64_t const, Fresh>> scalars) noexcept {
        return frame.template store_runs<kScalarCount, kScalarArgs>(op, &TraceEntry::arrays_, scalars);
    }

    // The tail of the op that op holds.  The op and the run are of the frame.
    // The run holds at most kScalarTailCapacity slots in each run that a
    // build or a load makes.
    template <class Fresh, class Holder>
        requires ::foundation::core::FrameHolder<Holder, DagArena, Fresh>
    static auto set_scalar_tail(DagFrame<Fresh>& frame, Holder const& op,
                                std::type_identity_t<DagFrameRun<ScalarTailSlot const, Fresh>> tail) noexcept {
        return frame.template store_runs<kTailCount, kScalarTail>(op, &TraceEntry::arrays_, tail);
    }

    // The op keeps its tail, which is empty in a new op.  The build of a region says it
    // for an op with no tail.  It has no work at run time.
    template <class Fresh, class Holder>
        requires ::foundation::core::FrameHolder<Holder, DagArena, Fresh>
    [[nodiscard, gnu::always_inline]] static auto keep_scalar_tail(DagFrame<Fresh>& frame, Holder const& op) noexcept {
        return frame.template keep_runs<kScalarTail>(op, &TraceEntry::arrays_);
    }

    // Stops the build unless the doors above that gave the objects filled each array of
    // the entry, or kept it by name.  A code that must fill each array of an op calls it
    // after the last door, such as the build and the load of a region.  It has no work at
    // run time.
    template <class... Stored>
    [[gnu::always_inline]] static constexpr void require_each_run(Stored const&... stored) noexcept {
        decltype(arrays_)::require_each_run(stored...);
    }
};

struct TraceEntry::IterationRule {
    using left_out = ::foundation::core::LeftOut<
        // The compare reads each array and its count by itself.
        ^^TraceEntry::arrays_,
        // The row of the kernel table for the schema, and the compare reads the schema.
        ^^TraceEntry::kernel_id,
        // A byte that is always zero.
        ^^TraceEntry::pad0>;
};

// The condition a BranchNode checks to select an arm.  The hash of the
// Protocol family folds each field, the pad too, so a Guard that grows a
// field changes each guard hash.  That is a hash-format break: the merkle
// hash of each branch folds the guard hash, and the store keeps it.  The byte
// codec writes its 12 bytes in the image of a branch.
struct[[= ::fixy::derive_protocol{}]] Guard {
    // The guard hash and the image of a branch hold the value, so each value
    // is written out, and a value pin in the check file holds it.
    enum class Kind : uint8_t {
        SHAPE_DIM = 0,
        SCALAR_VALUE = 1,
        DTYPE = 2,
        DEVICE = 3,
        OP_SEQUENCE = 4,  // the op at op_index matches the expected schema
    };

    Kind kind = Kind::SHAPE_DIM;
    // The hash folds a FixedArray as its elements, the same as a C array.
    [[= ::fixy::pad_part{}]] ::foundation::core::FixedArray<uint8_t, 3> pad{};
    OpIndex op_index;
    uint16_t arg_index = 0;  // SHAPE_DIM, DTYPE, DEVICE
    uint16_t dim_index = 0;  // SHAPE_DIM
};

// The header of a serialized node holds the value, so each value is written
// out, and a value pin in the check file holds it.
enum class TraceNodeKind : uint8_t {
    REGION = 0,
    BRANCH = 1,
    LOOP = 2,
    TERMINAL = 3,
};

// A kind byte recovered from persisted state is untrusted.  A byte that
// names no kind widens to a value that no switch arm matches and that every
// equality test against a real kind falls through, so control flow goes
// silently wrong instead of failing.  The reader of a header reads the kind
// with fixy::enum_from (read_enumerator of crucible/Serialize.h), which
// refuses such a byte.

struct TraceNode;
struct RegionNode;
struct BranchNode;
struct LoopNode;

// A Ref of a node or a plan of the DAG, with the brand of the DAG arenas.
template <class T>
using DagRef = ::fixy::Ref<T, DagArena>;

// A link to one node of the DAG, or no node.  The node is in a DAG arena, and
// the link only borrows it with the brand of the arena.  The empty link is
// the null pointer, so a link takes eight bytes.
using TraceLink = ::fixy::Option<DagRef<TraceNode>>;

// A link to one region of the DAG, or no region, as TraceLink is.  A table of
// the pipeline that holds the regions of many sites, such as the region cache
// or the slot of a publication, holds each region in this form.
using RegionLink = ::fixy::Option<DagRef<RegionNode>>;
using ConstRegionLink = ::fixy::Option<DagRef<RegionNode const>>;

// A body of a door that lends a region in the call, such as with_region of the
// region store or of the table of leases: it reads the region with no throw,
// gives nothing or a value that borrows only from calls, and passes the gates of a
// frame body (FrameGates of foundation/core/DoorGates.h).  So the body gives no link
// of the region out, neither as its value nor through a capture: ::fixy::to of
// a node gives a link, and each of the two gates refuses it.  The plugin reads
// a link of the DAG as a borrow of its arena, and no named object ends that
// arena.  So a link that left the call would stay readable past the end that
// frees its region, and only such a door keeps each read inside the life of the
// region.
template <class Body>
concept RegionReadBody = std::is_nothrow_invocable_v<Body&&, RegionNode const&>
                      && (std::is_void_v<std::invoke_result_t<Body&&, RegionNode const&>>
                          || ::foundation::core::BorrowsOnlyFromCalls<std::invoke_result_t<Body&&, RegionNode const&>>)
                      && ::foundation::core::FrameGates<Body>;

// The answer of a door that lends a region: the value of the body, or Unit for
// a body that gives nothing, or none when the door holds no region.
template <class Body>
using RegionReadAnswer =
    ::fixy::Option<::foundation::core::body_value_t<std::invoke_result_t<Body&&, RegionNode const&>>>;

// The answer of a door that lends a region that it holds: the value of body
// on the region, or Unit for a body that gives nothing.  Complexity: the body.
template <class Body>
    requires RegionReadBody<Body>
[[nodiscard]] RegionReadAnswer<Body> answer_region_read(RegionNode const& region, Body&& body) noexcept {
    if constexpr (std::is_void_v<std::invoke_result_t<Body&&, RegionNode const&>>) {
        static_cast<Body&&>(body)(region);
        return RegionReadAnswer<Body>::some(::fixy::Unit{});
    } else {
        return RegionReadAnswer<Body>::some(static_cast<Body&&>(body)(region));
    }
}

// A link of a node to the node that it continues to or runs, as a slot of a
// frame (foundation/core/ArenaFrame.h).  Only frame.store fills it, with a
// holder and a node of one frame, so the node of the link is in the arena of
// its holder.  A const node gives the node of each such link only as const,
// so a reader of a const region writes no node that the region reaches.  The
// link takes eight bytes too.
using NodeLink = ::foundation::core::FrameLink<TraceNode, DagArena>;

// A slot of a run of a node, as NodeLink is a slot of a link: only frame.store
// fills it, with a holder and a run of one frame, so the run is in the arena
// of its holder.  Its reads are the reads of an ArenaRun.
template <class T>
using DagRunSlot = ::foundation::core::FrameRunSlot<T, DagArena>;

// A kind of node of the DAG: TraceNode or a class that derives from it.
template <class Node>
concept DagNodeType = std::is_class_v<Node> && !std::is_const_v<Node>
                   && (std::is_same_v<Node, TraceNode> || std::is_base_of_v<TraceNode, Node>);

// Nodes live in a DAG arena and are never freed individually.  The class
// states the brand of the arena family, so to(node) gives a Ref with the
// DagArena brand.  That is sound because each constructor takes the build key of
// its node (ArenaBuildKey of foundation/core/Ref.h), so only a
// BumpArena<DagArena> builds a node, and no node copies or moves out of its
// arena.
//
// The node classes are a class family with a tag (foundation/core/ClassFamily.h):
// the kind of a node names its class.  A bare node is the terminal.
struct[[= ::fixy::family_base{}]] TraceNode {
    using brand_type = DagArena;

    // A bare node: the own tag of the family, TERMINAL.
    explicit constexpr TraceNode(::foundation::core::ArenaBuildKey<DagArena, TraceNode> key) noexcept
        : kind{::fixy::mint_family_role<TraceNode>(key).tag()} {}
    // The base of a node of a member class.  The constructor of that class
    // gives the role of its own build key, so the kind names the class of the
    // node.
    constexpr TraceNode(::fixy::FamilyRole<TraceNode> role,
                        ::foundation::core::ArenaBuildKey<DagArena, TraceNode> /*key*/) noexcept
        : kind{role.tag()} {}
    TraceNode(TraceNode const&) = delete("a node lives in its DAG arena: link the node, do not copy it");
    TraceNode(TraceNode&&) = delete("a node lives in its DAG arena: link the node, do not move it");
    TraceNode& operator=(TraceNode const&) = delete("a node lives in its DAG arena: link the node, do not copy it");
    TraceNode& operator=(TraceNode&&) = delete("a node lives in its DAG arena: link the node, do not move it");
    ~TraceNode() = default;

    // The tag of the class of the node.  Only the two constructors above write
    // it.  The field is const, so no later write gives a node the tag of a
    // different class, under which the doors below would give it as that class.
    TraceNodeKind const kind;
    [[= ::fixy::pad_part{}]] ::foundation::core::FixedArray<uint8_t, 7> pad{};
    // Identity of this node and every descendant.  The field stays a bare
    // MerkleHash because wrapping it would change the layout.
    MerkleHash merkle_hash;
    // The continuation.  A TERMINAL node has none.  The link is an address of this
    // process, and the caller of a load links the node again.
    [[= ::fixy::local_part{}]] NodeLink next{};

    // The family: the tag member, the tag of a bare node, and the class of
    // each other tag.
    using class_family = ::fixy::ClassFamily<
        &TraceNode::kind, TraceNodeKind::TERMINAL, ::fixy::family_member<TraceNodeKind::REGION, RegionNode>,
        ::fixy::family_member<TraceNodeKind::BRANCH, BranchNode>, ::fixy::family_member<TraceNodeKind::LOOP, LoopNode>>;

    // A node that has not been through recompute_merkle carries hash 0, and
    // comparing that against a stored hash reports a spurious mismatch.  This
    // accessor makes "the hash is computed" a precondition instead.  It spells
    // the return type out because the alias for it needs MerkleHash complete
    // and so is declared below.
    [[nodiscard]] ::fixy::Refined<::fixy::non_zero, MerkleHash> computed_merkle_hash() const noexcept {
        CRUCIBLE_PRE(::foundation::decide::is_non_zero(merkle_hash));
        return ::fixy::mint_refined<::fixy::non_zero>(merkle_hash);
    }

    // The node as a region, a branch or a loop, or no value when its kind is
    // a different kind.  The doors read the kind through the doors of the
    // class family, so no code of the product casts a node.  Each door gives a
    // Ref with the DagArena brand, the brand of each link of the DAG.
    [[nodiscard]] ::fixy::Option<DagRef<RegionNode>> as_region() noexcept;
    [[nodiscard]] ::fixy::Option<DagRef<BranchNode>> as_branch() noexcept;
    [[nodiscard]] ::fixy::Option<DagRef<LoopNode>> as_loop() noexcept;
    [[nodiscard]] ::fixy::Option<DagRef<RegionNode const>> as_region() const noexcept;
    [[nodiscard]] ::fixy::Option<DagRef<BranchNode const>> as_branch() const noexcept;
    [[nodiscard]] ::fixy::Option<DagRef<LoopNode const>> as_loop() const noexcept;

    // The node as a region, a branch or a loop, for a walk that read the kind
    // before.  A node of a different kind ends the process in each build.
    // These doors give no Option, so a walk that knows the kind tests the
    // kind once.
    [[nodiscard]] DagRef<RegionNode> expect_region() noexcept;
    [[nodiscard]] DagRef<BranchNode> expect_branch() noexcept;
    [[nodiscard]] DagRef<LoopNode> expect_loop() noexcept;
    [[nodiscard]] DagRef<RegionNode const> expect_region() const noexcept;
    [[nodiscard]] DagRef<BranchNode const> expect_branch() const noexcept;
    [[nodiscard]] DagRef<LoopNode const> expect_loop() const noexcept;
};

// Zero is the "never built" hash.  A TERMINAL node legitimately carries
// MerkleHash{}, but it is a sentinel leaf, never a root: two unbuilt subtrees
// both hashing to zero compare equal, so a zero root is accepted as proof of
// equivalence with anything.  A caller that persists or transmits a root
// takes this witness instead.
using ValidMerkleRoot = ::fixy::Refined<::fixy::non_zero, MerkleHash>;

[[nodiscard, gnu::pure]] inline constexpr MerkleHash make_merkle_root(ValidMerkleRoot raw) noexcept {
    return raw.value();
}

// Zero is the "never folded" content hash.  An empty op list produces it by
// design, so the empty region is the one place it is legal.  Everywhere the
// hash is a key it must be non-zero: two unrelated regions that both lack a
// computed hash would otherwise share a cache slot, and a zero mixed into a
// parent merkle hash is a no-op that hides the missing body.
using ValidContentHash = ::fixy::Refined<::fixy::non_zero, ContentHash>;

[[nodiscard, gnu::pure]] inline constexpr ContentHash make_content_hash(ValidContentHash raw) noexcept {
    return raw.value();
}

// A compilable sequence of ops.
struct RegionNode : TraceNode {
    explicit constexpr RegionNode(::foundation::core::ArenaBuildKey<DagArena, RegionNode> key) noexcept
        : TraceNode{::fixy::mint_family_role<TraceNode>(key), std::move(key).for_base<TraceNode>()},
          compiled{::fixy::kept_slot_key<RegionNode, DagArena>{}, *this} {}

    ContentHash content_hash;
    // The hash of the numerics policy and the eager word that the content
    // hash folds (compute_numerics_hash), or zero for a region that a caller
    // hashed with no policy.  A load of the region folds the ops under it
    // again to check the content hash.
    NumericsHash numerics;
    // One writer publishes the compiled kernel once and every reader
    // acquire-loads it.  A reader only reads the kernel, so the slot holds
    // a kernel of const.  The slot owns a share of the arena of the kernel, and
    // the end of the arena of the region gives it back.  So a region keeps its
    // kernel after the compile and the cache end.  The slot is one word, so the
    // 88-byte layout below holds.  The kernel is an address of this process, so
    // an image holds none.
    [[= ::fixy::local_part{}]] ::fixy::KeptSlot<CompiledKernel const, KernelArena> compiled;

    // The ops are in the arena of the node, and the node only borrows them as
    // a run slot of a frame.  A region only reads its ops.  The writer of an image
    // writes the count of the ops and each op, and not the slot.
    [[= ::fixy::local_part{}]] DagRunSlot<TraceEntry const> ops{};

    SchemaHash first_op_schema;

    // Wall-clock execution time in milliseconds.  The field stays a bare
    // float because the layout is locked and the persisted form reads these
    // raw bits.  set_measured_ms carries the non-negative, finite invariant.
    float measured_ms = 0.0f;

    // Which compiled variant is active.  Zero means none is selected yet.
    // Variants are registered in increasing order, so a newer variant always
    // carries a larger id and the counter only ever moves forward.  The
    // counter is unbounded rather than capped, because the ceiling is the
    // runtime cache population and not a compile-time table size.
    using VariantCounter = ::fixy::Monotonic<uint32_t>;
    VariantCounter variant_id = ::fixy::mint_monotonic<uint32_t>(0u);

    // The memory plan of the region, in the arena of the region.  A region
    // has no plan until the liveness analysis runs.  The writer of an image writes
    // if there is a plan and then the plan, and not the link.
    [[= ::fixy::local_part{}]] PlanSlot plan{};

    void set_measured_ms(float ms) noexcept {
        CRUCIBLE_PRE(ms >= 0.0f);  // >= also rejects NaN
        CRUCIBLE_PRE(!::fixy::fp::is_inf(ms));
        measured_ms = ms;
    }

    [[nodiscard, gnu::pure]] bool has_measurement() const noexcept { return measured_ms > 0.0f; }

    [[nodiscard, gnu::pure]] bool has_variant() const noexcept { return variant_id.get() != 0u; }

    // The count of ops.  The loader takes at most CDAG_MAX_OPS ops, and a
    // region of the pipeline counts its ops in 32 bits.
    [[nodiscard]] uint32_t num_ops() const noexcept {
        const size_t count = ops.size();
        CRUCIBLE_PRE(count <= ::fixy::max_of<uint32_t>);
        return static_cast<uint32_t>(count);
    }

    // The op at index, which is below num_ops().  An index at or past the
    // count ends the process.
    [[nodiscard]] const TraceEntry& op_at(uint32_t index) const noexcept {
        return *ops.view().get(index).expect("an op index of a region is below its count of ops");
    }

    // True when the region holds an opaque op (kOpaqueOpSchema of
    // crucible/Types.h): an op that PyTorch computed and Crucible did not, so
    // the region does not compute each of its ops, and its result is not the
    // result of a Crucible kernel alone.  The query reads the ops and keeps no
    // field, so the persisted layout of the node stays as it is.  O(ops): call
    // it once for a decision about the region, not for each op.
    [[nodiscard]] bool has_opaque_op() const noexcept {
        for (const TraceEntry& op : ops.view()) {
            if (op.schema_hash == kOpaqueOpSchema) return true;
        }
        return false;
    }

    // The field itself stays bare because the layout is locked.  A region
    // built from zero ops hashes to zero by design, and this accessor
    // refuses that case: those callers read content_hash directly.
    [[nodiscard]] ValidContentHash computed_content_hash() const noexcept {
        CRUCIBLE_PRE(::foundation::decide::is_non_zero(content_hash));
        return ::fixy::mint_refined<::fixy::non_zero>(content_hash);
    }

    // There is no way back to zero.  The non-zero gate sits on this boundary
    // rather than only inside the counter so that a caller passing zero is
    // reported against set_variant.
    void set_variant(uint32_t new_id) noexcept {
        CRUCIBLE_PRE(::foundation::decide::is_non_zero(new_id));
        variant_id.advance(new_id);
        // The advance above writes the id, so the check is an oracle of the
        // test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, variant_id.get() == new_id);
    }
};

// A guard point where execution can diverge.  Arms are kept sorted by value.
struct BranchNode : TraceNode {
    explicit constexpr BranchNode(::foundation::core::ArenaBuildKey<DagArena, BranchNode> key) noexcept
        : TraceNode{::fixy::mint_family_role<TraceNode>(key), std::move(key).for_base<TraceNode>()} {}

    Guard guard;

    // One arm: the guard value and the node that the arm runs.  A const arm
    // gives its node only as const.  The target is a slot of a frame, so an
    // arm does not copy or move, and an arena builds a run of arms with
    // build_array, one arm for each position.  frame.store fills the target
    // of the FrameElement of each arm.
    class Arm {
    public:
        int64_t value = 0;  // the observed guard outcome
        // The node that the arm runs.  An arm of a loaded branch has no
        // target until a caller resolves it.
        NodeLink target{};

        constexpr Arm() noexcept = default;
        constexpr explicit Arm(int64_t guard_value) noexcept : value{guard_value} {}

        // The target of the arm.  A hash of the branch reads the target of
        // each arm, so an arm with no target ends the process here.
        [[nodiscard]] TraceNode& resolved_target() noexcept {
            return *target.expect("an arm of the branch has no target: resolve the targets of a "
                                  "loaded branch before a walk reads them");
        }
        [[nodiscard]] TraceNode const& resolved_target() const noexcept {
            return *target.expect("an arm of the branch has no target: resolve the targets of a "
                                  "loaded branch before a walk reads them");
        }
    };

    uint32_t pad1 = 0;  // the bytes between the guard and the arms
    // The inherited next points at the merge node where all arms reconverge.

    // The run of the arms, in the arena of the node.  frame.store fills the
    // slot, and arms() reads it.
    DagRunSlot<Arm> arm_run{};

    // The arms.  A const branch gives its arms only as const, so a reader of
    // a const branch writes no node that an arm links.
    [[nodiscard]] ::fixy::View<Arm> arms() noexcept { return arm_run.view(); }
    [[nodiscard]] ::fixy::View<Arm const> arms() const noexcept { return arm_run.view(); }

    // The count of arms.  The loader takes at most CDAG_MAX_BRANCH_ARMS arms.
    [[nodiscard]] uint32_t num_arms() const noexcept {
        const size_t count = arm_run.size();
        CRUCIBLE_PRE(count <= ::fixy::max_of<uint32_t>);
        return static_cast<uint32_t>(count);
    }

    // Sortedness is load-bearing: replay narrows with `arms[mid].value < val`,
    // so unsorted arms route to the wrong target, and that only surfaces much
    // later as a replay divergence against a region that hashes identically.
    // Adjacent-pair comparison admits duplicate values, because two guards
    // that compare equal are not structurally forbidden.
    [[nodiscard, gnu::cold]] bool are_arms_sorted_by_value() const noexcept {
        for (const ::fixy::View<Arm const, 2> pair : arm_run.view().windows<2>())
            if (pair.at(::fixy::index<1>()).value < pair.at(::fixy::index<0>()).value) return false;
        return true;
    }
};

// Carries one of the loop body's outputs back to one of its inputs for the
// next iteration.
struct[[= ::fixy::derive_protocol{}]] FeedbackEdge {
    uint16_t output_idx = 0;
    uint16_t input_idx = 0;

    [[nodiscard]] friend constexpr bool operator==(FeedbackEdge, FeedbackEdge) noexcept = default;
};

// Cyclic computation held inside the acyclic DAG: an acyclic body sub-DAG
// plus feedback edges and a termination condition.  The inherited next
// continues after every iteration has run.  The merkle hash of a loop folds
// the value of its kind, and a value pin in the check file holds it.
enum class LoopTermKind : uint8_t {
    REPEAT = 0,
    UNTIL = 1,
};

struct LoopNode : TraceNode {
    explicit constexpr LoopNode(::foundation::core::ArenaBuildKey<DagArena, LoopNode> key) noexcept
        : TraceNode{::fixy::mint_family_role<TraceNode>(key), std::move(key).for_base<TraceNode>()} {}

    ContentHash body_content_hash;
    // The first node of the body: a chain that ends in TERMINAL.  make_loop
    // sets it, and replay refuses a loop with an empty body.  A const loop
    // gives the body only as const.
    NodeLink body{};
    // The edges are in the arena of the node, and the node only borrows them
    // as a run slot of a frame.  A loop only reads its edges.
    DagRunSlot<FeedbackEdge const> feedback_edges{};
    LoopTermKind term_kind = LoopTermKind::REPEAT;
    uint8_t pad_l0 = 0;
    uint16_t pad_l1 = 0;
    uint32_t repeat_count = 0;  // REPEAT: the fixed count.  UNTIL: iterations observed
    float epsilon = 0.0f;  // convergence threshold, UNTIL only
    float measured_body_ms = 0.0f;

    // The count of edges.  make_loop takes a count of 16 bits.
    [[nodiscard]] uint16_t num_feedback() const noexcept {
        const size_t count = feedback_edges.size();
        CRUCIBLE_PRE(count <= ::fixy::max_of<uint16_t>);
        return static_cast<uint16_t>(count);
    }

    // Unlike an empty region, a zero body hash is never legal here: the only
    // factory for a LoopNode folds a non-empty body chain, so zero means the
    // body was never populated.
    [[nodiscard]] ValidContentHash computed_body_content_hash() const noexcept {
        CRUCIBLE_PRE(::foundation::decide::is_non_zero(body_content_hash));
        return ::fixy::mint_refined<::fixy::non_zero>(body_content_hash);
    }
};

// The doors of the class family read the kind and give the node as its class,
// with the DagArena brand that each node class states.  expect_member tests
// the kind with a fatal invariant, which GCC folds after a switch on the kind.
inline ::fixy::Option<DagRef<RegionNode>> TraceNode::as_region() noexcept {
    return ::fixy::try_member<RegionNode>(*this);
}

inline ::fixy::Option<DagRef<BranchNode>> TraceNode::as_branch() noexcept {
    return ::fixy::try_member<BranchNode>(*this);
}

inline ::fixy::Option<DagRef<LoopNode>> TraceNode::as_loop() noexcept { return ::fixy::try_member<LoopNode>(*this); }

inline ::fixy::Option<DagRef<RegionNode const>> TraceNode::as_region() const noexcept {
    return ::fixy::try_member<RegionNode>(*this);
}

inline ::fixy::Option<DagRef<BranchNode const>> TraceNode::as_branch() const noexcept {
    return ::fixy::try_member<BranchNode>(*this);
}

inline ::fixy::Option<DagRef<LoopNode const>> TraceNode::as_loop() const noexcept {
    return ::fixy::try_member<LoopNode>(*this);
}

inline DagRef<RegionNode> TraceNode::expect_region() noexcept { return ::fixy::expect_member<RegionNode>(*this); }

inline DagRef<BranchNode> TraceNode::expect_branch() noexcept { return ::fixy::expect_member<BranchNode>(*this); }

inline DagRef<LoopNode> TraceNode::expect_loop() noexcept { return ::fixy::expect_member<LoopNode>(*this); }

inline DagRef<RegionNode const> TraceNode::expect_region() const noexcept {
    return ::fixy::expect_member<RegionNode>(*this);
}

inline DagRef<BranchNode const> TraceNode::expect_branch() const noexcept {
    return ::fixy::expect_member<BranchNode>(*this);
}

inline DagRef<LoopNode const> TraceNode::expect_loop() const noexcept { return ::fixy::expect_member<LoopNode>(*this); }

// The functions below give a node to a body door, whose gate walks the parts
// of each class of the family.  So they stand after the definition of each
// node class.

// True when the link reaches the node.  The test compares the addresses of
// the two nodes.  The arm holds the Address of the node and no borrow: a node
// reaches the links of other nodes, so an arm that reaches a node reaches a
// writer of a sum of the type of the link, and the arm gate of the match
// refuses it.
[[nodiscard]] inline bool is_link_to(TraceLink const& link, TraceNode const& node) noexcept {
    return link.is_some_and([target = ::fixy::address_of(::fixy::to(node))](DagRef<TraceNode> const& linked) noexcept {
        return ::fixy::address_of(linked) == target;
    });
}

// True when a link of const reaches the node, as is_link_to above.
[[nodiscard]] inline bool is_link_to(::fixy::Option<DagRef<TraceNode const>> const& link,
                                     TraceNode const& node) noexcept {
    return link.is_some_and(
        [target = ::fixy::address_of(::fixy::to(node))](DagRef<TraceNode const> const& linked) noexcept {
            return ::fixy::address_of(linked) == target;
        });
}

// The step of a walk of a chain of the DAG: the continuation of a node, as a
// link with the constness of the link of the node (walk_chain of
// foundation/core/Walk.h).
struct NextNode final {
    [[nodiscard]] TraceLink operator()(DagRef<TraceNode> const& node) const noexcept { return node->next.option(); }
    [[nodiscard]] ::fixy::Option<DagRef<TraceNode const>>
    operator()(DagRef<TraceNode const> const& node) const noexcept {
        return node->next.option();
    }
};

// The nodes of the chain that starts at first, along the continuations, as a
// walk.  The walk reads each link one time.  Complexity: one step for each
// node that the walk reads.
[[nodiscard]] inline auto walk_trace(TraceLink first) noexcept { return ::fixy::walk_chain(first, NextNode{}); }

// The nodes of the chain that starts at first, as const, as walk_trace above.
[[nodiscard]] inline auto walk_trace(::fixy::Option<DagRef<TraceNode const>> first) noexcept {
    return ::fixy::walk_chain(first, NextNode{});
}

// The hash of the Protocol family of the edges as one run: their images one
// after the other, and then their count, so {A} and {A, A} differ and the
// order of the edges takes part.  An empty edge set hashes to 0, and a
// non-empty set never does: the one fold that gives 0 gives 1 here.
CRUCIBLE_PURE inline uint64_t feedback_signature(::fixy::View<const FeedbackEdge> edges) noexcept {
    if (edges.size() == 0) return 0;
    uint64_t const signature = ::fixy::hash(edges).raw();
    return signature == 0 ? uint64_t{1} : signature;
}

// The local Spec is the explicit projection onto the fields that carry
// termination identity.  Hashing the whole LoopNode instead would double
// count the body and the feedback edges, which are hashed on their own.  The
// hash of the Protocol family reads the epsilon by its bits.
CRUCIBLE_PURE inline uint64_t loopterm_hash(const LoopNode& ln) noexcept {
    struct[[= ::fixy::derive_protocol{}]] Spec {
        LoopTermKind const term_kind;
        uint32_t const repeat_count;
        float const epsilon;
    };
    return ::fixy::hash(Spec{ln.term_kind, ln.repeat_count, ln.epsilon}).raw();
}

// Pure is sound despite the pointer chase: the chain reachable through body
// and the content_hash of each region on it are both fixed at construction.
[[nodiscard, gnu::pure]] inline ContentHash compute_body_content_hash(TraceNode& body) noexcept {
    uint64_t body_hash_state = 0x9E3779B97F4A7C15ULL;
    for (const DagRef<TraceNode> node : walk_trace(::fixy::some(::fixy::to(body)))) {
        for (const DagRef<RegionNode>& region : node->as_region())
            body_hash_state = ::foundation::reflect::combine_ids(body_hash_state, region->content_hash.raw());
    }
    return ContentHash{::foundation::reflect::fmix64(body_hash_state)};
}

namespace side {

// The six fields of the word of the fields of a tensor (TensorFields).
struct TensorDtypeField final {};
struct TensorDeviceTypeField final {};
struct TensorDeviceIndexField final {};
struct TensorRankField final {};
struct TensorLayoutField final {};
struct TensorValueBitsField final {};

}  // namespace side

// The fields of a tensor in its word, one byte each from bit 0: the element
// type, the device type, the device index, the rank, the layout and the
// negative and conjugate bits.  Bits 48 to 63 are zero.
using TensorFields =
    ::fixy::PackedWord<uint64_t, ::fixy::BitField<side::TensorDtypeField, 8>,
                       ::fixy::BitField<side::TensorDeviceTypeField, 8>,
                       ::fixy::BitField<side::TensorDeviceIndexField, 8>, ::fixy::BitField<side::TensorRankField, 8>,
                       ::fixy::BitField<side::TensorLayoutField, 8>, ::fixy::BitField<side::TensorValueBitsField, 8>>;

// The flags of a tensor that its word folds, and those that it leaves out: the state of
// autograd, the contiguity, which follows from the strides, and the mark of a view, which
// changes no element.  Each known flag is in one of the two.
inline constexpr uint8_t kHashedTensorBits = meta_flags::IS_NEG | meta_flags::IS_CONJ;
inline constexpr uint8_t kTensorBitsLeftOut =
    meta_flags::IS_LEAF | meta_flags::HAS_GRAD_FN | meta_flags::IS_CONTIGUOUS | meta_flags::IS_VIEW;

// The fields of meta other than its rank, with the rank field zero.  The device
// comes through device_of.  This is the placement word of the overflow digest
// of vessel/torch/entry_slots.h, which folds the rank by itself.  Each value
// is a byte of its field, so each write has no test.
[[nodiscard, gnu::always_inline]] inline TensorFields placement_fields_of(const TensorMeta& meta) noexcept {
    const TensorDevice device = device_of(meta);
    return TensorFields{}
        .with_fitting<side::TensorDtypeField>(::fixy::bit_cast<uint8_t>(meta.dtype))
        .with_fitting<side::TensorDeviceTypeField>(::fixy::bit_cast<uint8_t>(device.type()))
        .with_fitting<side::TensorDeviceIndexField>(::fixy::bit_cast<uint8_t>(device.index()))
        .with_fitting<side::TensorLayoutField>(::fixy::bit_cast<uint8_t>(meta.layout))
        .with_fitting<side::TensorValueBitsField>(static_cast<uint8_t>(meta.flags & kHashedTensorBits));
}

// The fields of meta: its placement fields and its rank.
[[nodiscard, gnu::always_inline]] inline TensorFields tensor_fields_of(const TensorMeta& meta) noexcept {
    return placement_fields_of(meta).with_fitting<side::TensorRankField>(meta.ndim.count());
}

// The word of one tensor in the content hash of a region.  It folds each fact
// of the tensor that changes the elements that an op reads:
//
//   - The sum of its extents and strides times their constants (dims,
//     DimHash.h).
//   - Its element type and its device, in the bits 0 to 23 (TensorFields).  The device comes
//     through device_of, so the word agrees with the equality of a device:
//     one index for the host.  Each field is the byte of its value, so the
//     element type Undefined (-1) is the byte 0xFF and sets no other field.
//   - Its rank, its layout and its negative and conjugate bits, in the bits
//     24 to 47.  A lane of extent zero and stride zero adds nothing to the
//     fold of the dims, so only the rank tells [4, 0] from [4].
//   - Its storage offset, times kStorageOffsetMix of DimHash.h.
//   - The source of its storage, times kStorageSourceMix of DimHash.h.  Only a
//     region gives a source.  The guard word of an op runs before its region,
//     so it takes the source none, which adds nothing.
//
// A tensor of rank zero, the strided layout, no bit and the offset zero gives
// the word of the format before the rank, the layout, the bits and the offset
// folded.  The guard word of an op folds this word for each input too
// (compute_shape_hash of vessel/torch/entry_slots.h), so the guard and the
// content hash tell two inputs apart in the same way.
//
// The vector routine and the scalar routine of DimHash.h give the same dims
// (test_simd).  The content hash takes the vector routine, and the guard of
// the hot path takes the scalar loop, which reads only the lanes below the
// rank of the input.
//
// The word is part of the content-hash format.  A change of it changes each
// stored content hash and each guard word, so it needs a new GUARD_WORD_VERSION
// (crucible/GuardWordVersion.h).
[[nodiscard, gnu::always_inline]] inline uint64_t pack_tensor_word(const TensorMeta& meta, const DimHashDet& dims,
                                                                   StorageSource source = {}) noexcept {
    const uint64_t offset_word = static_cast<uint64_t>(meta.storage_offset) * detail::kStorageOffsetMix;
    const uint64_t source_word = uint64_t{source.bits()} * detail::kStorageSourceMix;
    return (raw_dim_hash(dims) + offset_word + source_word) ^ tensor_fields_of(meta).bits();
}

// Facts of the content hash
//
// Four classes below name each field that the content hash of a region reads, of a
// tensor, of a scalar of a tail, of an op and of a region.  The rule beside each class
// names each other field, with the reason.  Two of these are no value but a slot of
// arrays that the hash does read: arrays_ of an op and ops of a region.  The check file of this
// header asks for one answer for each field (pairs_each_field of
// foundation/core/FieldPairs.h).  So a field that a person adds to one of the four stops
// the build, until it is in the hash or in a list.  test_content_hash_fields changes
// each field, and it holds the hash to the lists.  No object of the four classes exists.
//
// Two programs that differ only in a field of a list have one hash, and thus one region in
// a store.  The replay of the region follows both programs, because it compares the guard
// word of each op, which leaves the same fields out.  This is correct while PyTorch
// computes each op in the modes of the live thread.  A reason with the words "no kernel
// reads it" names a fact that a kernel of a region must know.  Before the first such
// kernel, the fact moves into the hash.

struct TensorHashFacts {
    TensorDimArray sizes{};
    TensorDimArray strides{};
    TensorRank ndim{};
    ScalarType dtype{};
    DeviceType device_type{};
    int8_t device_idx = 0;
    Layout layout{};
    // The negative and the conjugate bit alone (kHashedTensorBits).
    TensorFlags flags{};
    int64_t storage_offset = 0;
};

struct TensorHashRule {
    using left_out = ::foundation::core::LeftOut<
        // The address and the number of an allocation of one process.
        ^^TensorMeta::data_ptr, ^^TensorMeta::storage_generation,
        // The state of autograd, which PyTorch keeps for the live tensor.  An operator of
        // PyTorch can read the request for a gradient, as torch.matmul does, so a replay takes
        // the requests of a watched iteration (Vigil::find_watched_requests).  No kernel of a
        // region reads it.
        ^^TensorMeta::requires_grad, ^^TensorMeta::output_nr, ^^TensorMeta::grad_fn_hash,
        // The count of the writes to the storage, which grows at each iteration.
        ^^TensorMeta::version,
        // The size of the whole storage.  The sizes, the strides and the offset give the
        // elements that an op reads from its view.  The op resize_ is an exception: a larger
        // storage takes the old bytes over, and their count is in no name.  PyTorch computes
        // resize_ from the live size, and no kernel reads it.
        ^^TensorMeta::storage_nbytes>;
};

struct TailHashFacts {
    uint8_t position = 0;
    ScalarType2 tag{};
    TailRole role{};
    // For a length and for the count of the tensors with no record.  The value of a
    // scalar of a tail is an input of the region, or the digest slot folds it.
    int64_t value = 0;
};

struct TailHashRule {
    using left_out = ::foundation::core::LeftOut<^^ScalarTailSlot::pad>;
};

struct OpHashFacts {
    SchemaHash schema_hash{};
    ShapeHash shape_hash{};
    OpDepth depth{};
    ScalarSlotKinds scalar_kinds{};
};

struct TraceEntry::HashRule {
    using left_out = ::foundation::core::LeftOut<
        // The module and the line of the call.  They change no result.
        ^^TraceEntry::scope_hash, ^^TraceEntry::callsite_hash,
        // The gradient mode of the recording.  PyTorch computes each live op in the mode of its
        // thread, and a replay takes the mode of the forward that it follows (Vigil::WatchedRequests).
        ^^TraceEntry::grad_enabled,
        // The mutability, which the schema gives, and the inference mode, the phase and the
        // torch function mode of the recording.  PyTorch takes those of the live thread, and
        // no kernel reads it.
        ^^TraceEntry::flags,
        // The row of the kernel table for the schema, in the process that recorded the op.
        // An op of a store keeps that row, so it can differ from the row of this process.
        // PyTorch picks the kernel of the live op, and no kernel reads it.
        ^^TraceEntry::kernel_id,
        // A byte that is always zero.
        ^^TraceEntry::pad0,
        // The hash does read the arrays.  They are in no pair, because the fold answers for
        // each of them with its binding of run_indexes().
        ^^TraceEntry::arrays_>;
};

struct RegionHashFacts {
    // The policy and the eager word of the run, or zero for a region with no policy.
    NumericsHash numerics{};
};

struct RegionHashRule {
    using left_out = ::foundation::core::LeftOut<
        // The place of the node in its DAG.  The merkle hash folds the content hash.
        ^^TraceNode::kind, ^^TraceNode::merkle_hash, ^^TraceNode::next,
        // Bytes that are always zero.
        ^^TraceNode::pad,
        // The hash itself.
        ^^RegionNode::content_hash,
        // The hash does read the ops.  They are in no pair, because OpHashFacts answers for
        // each field of an op.  The first op gives its schema.
        ^^RegionNode::ops, ^^RegionNode::first_op_schema,
        // What a region gets after its hash: the kernel, its variant and its time.
        ^^RegionNode::compiled, ^^RegionNode::variant_id, ^^RegionNode::measured_ms,
        // The memory plan, for one rank, one world size and one device ability.  The load
        // compares none of the three with those of the run, and no kernel reads the plan.
        ^^RegionNode::plan>;
};

// The whole region content-hash format, and the only place it is written.
//
// A region's content hash is the compiler's cache key, so it has to come out
// the same from every producer.  It has three steps — the seed, the per-op
// mix, and the finalizer — and all three are part of the format.  Two
// producers exist: the span fold below, and the streaming fold the
// background thread runs as it builds a region out of the drained ring.  A
// producer that spelled any one of the three steps for itself would move
// independently of the other, and the two hashes for one region would then
// disagree with no build failure to say so.
//
// Hence this object rather than three loose pieces: a producer drives it and
// cannot reach the steps.  Changing a step here changes every producer at
// once, and invalidates every stored content hash — which the frozen vectors
// in test_merkle_dag are there to make loud.
class ContentHashFold {
public:
    // The tag a producer passes to say that it selects no numerics at all,
    // as opposed to having forgotten to pass the recipe it does have.
    //
    // The two give the same 64 bits, because the no-recipe path folds
    // nothing, but they are two spellings in the source code.  Each
    // constructor takes the recipe or this tag, so a producer that omits the
    // recipe does not compile.  A producer that has no recipe says so at the
    // construction site, where a reader looking for the recipe finds the
    // answer.
    //
    // Passing this tag is a claim about the producer, not about the region:
    // "nothing in this build selects a numerical recipe, so every region it
    // hashes is under the same unnamed numerics".  The claim stops holding
    // when the producer gets a recipe source, and a search for `NoRecipe`
    // finds each site to revisit then.
    struct NoRecipe {};

    ContentHashFold() = delete("a content hash is a numerics-specific cache key, so a fold has to "
                               "state which NumericalRecipe it covers: pass compute_recipe_hash(recipe), "
                               "or pass ContentHashFold::NoRecipe{} to state that this producer selects none");

    explicit constexpr ContentHashFold(NoRecipe) noexcept {}

    // The recipe folds in before any op so its contribution propagates
    // through every later mix.  Folding it after the ops would barely
    // perturb the result for short op sequences.
    //
    // Folding a recipe makes the hash recipe-specific, so two regions with
    // byte-identical ops but different numerical recipes land in different
    // kernel-cache slots.  Without that, a kernel compiled under one recipe
    // would serve lookups made under another.
    //
    // A recipe hash of zero is the hash of no recipe, and a fold of it would
    // give the hash of the NoRecipe path.  The end-of-region marker is no
    // recipe hash either.  The hash is a FoldableRecipeHash, which only
    // compute_recipe_hash makes, so the type refuses the two values.
    explicit ContentHashFold(FoldableRecipeHash recipe) noexcept {
        state_ = ::foundation::reflect::combine_ids(state_, recipe.value().raw());
    }

    // The fold of a region that the background pipeline records: the hash of
    // the numerics policy of the run and of the eager word folds in before
    // any op, as a recipe does.  So two runs of the same ops under two
    // policies, or under two eager words, give two content hashes.  A hash of
    // zero is the hash of no policy, and a FoldableNumericsHash is never zero.
    explicit ContentHashFold(FoldableNumericsHash numerics) noexcept {
        state_ = ::foundation::reflect::combine_ids(state_, numerics.value().raw());
    }

    [[gnu::always_inline]] void fold(const TraceEntry& op_record) noexcept { fold_entry_(state_, op_record); }

    [[nodiscard, gnu::always_inline]] ContentHash finish() const noexcept {
        return ContentHash{::foundation::reflect::fmix64(state_)};
    }

private:
    // The per-entry contribution to a region's content hash.  It is private
    // because a second copy of the fold would drift, and two disagreeing
    // hashes for one region destroy the suffix and kernel sharing that
    // compares them.
    //
    // The fold order is part of the hash format.  Changing the order, or what
    // each step mixes in, invalidates every stored content hash.
    //
    // Every step is the same chain: `state = fmix64(state ^ input)`, for the
    // tensors, the scalars and the schema hash.  fmix64 is a permutation and
    // has no absorbing value, so a zero input needs no special case, and one
    // spelling covers the whole fold.  See the fmix64 doc-block in
    // foundation/reflect/Mix.h.
    //
    // The count folds unconditionally, before the values, so that N arguments
    // differ from M even when the first min(N, M) agree, and so an op with
    // neither tensors nor scalars still perturbs the accumulator.
    //
    // Per tensor, the dimensions XOR-fold into one value and a single step
    // merges it with the packed metadata.  The alternative, one step per
    // dimension, makes each mix depend on the previous result and cannot
    // pipeline.  The two are XORed into one operand rather than folded in
    // separate steps for that reason; they are disjoint in meaning, and a
    // permutation cannot lose either one.
    //
    // The op folds its depth and its two tensor counts in one step after the
    // schema.  A post-order list does not show its nesting: "B inside A" and
    // "B, then A" are one list, and the depth of B tells them apart.  The
    // counts keep the inputs and the outputs of an op apart.
    //
    // Each input folds its metadata with its source (StorageSource of
    // crucible/Types.h): the output of the op that wrote it, or the number of
    // its external storage.  So two regions that read the same tensors in a
    // different order hash apart.  Two outputs of one op and two external
    // storages can have the same metadata, and their sources tell them apart.
    // Each output folds its metadata, so the shape of an output that no later
    // op reads is part of the hash too.
    //
    // A region names no buffer of the program.  When mean and std are two
    // buffers of a model, (x - mean) / std and (x - std) / mean are one function
    // of the external storages 0, 1 and 2, so the two programs have one hash.
    // The prepare of a replay binds each external storage to the tensor that
    // the live forward reads there.  When mean and std are two outputs of one
    // op, their ports tell the two programs apart.
    //
    // Each output also folds the source of its storage before the op.  The
    // inputs and the schema give it for most ops.  An op with a storage as an
    // argument, such as set_, takes a storage that no input names.  The kernel of
    // resize_ reads the size of the storage: a storage that must grow is a new
    // one, and another one keeps the elements past the end of the input.  A new
    // one takes the old bytes over, and no step folds their count (storage_nbytes
    // of TensorHashRule).
    //
    // No slot id folds.  The source of each input gives the wiring, and a slot
    // id adds only the number that the build gave a storage.  The build gives
    // a new slot to an output at the address of a dead storage, so the number
    // can depend on the allocator for a storage with no known generation.  The
    // number of an external storage counts only the external storages.
    //
    // The guard word of the op (shape_hash, compute_shape_hash of
    // vessel/torch/entry_slots.h) folds after the schema.  The replay, the
    // alignment and the detector tell two ops apart by the schema and that
    // word.  So two regions with one hash have the same guard words, and the
    // suffix merge and the store of the Cipher, which compare hashes, never
    // give a region the node of a region that the guard tells apart.
    //
    // The arrays of the inputs hold one count (TraceEntry::set_inputs), and so
    // do the arrays of the outputs (TraceEntry::set_outputs), so one index
    // reads the two of each side.
    [[gnu::always_inline]] static void fold_entry_(uint64_t& content_hash_state, const TraceEntry& op_record) noexcept {
        // The binding names each array of the op.  So an array that a person adds stops
        // the build here, until this function folds it or leaves it out by name, as it
        // leaves out the slot ids.
        [[maybe_unused]] const auto [output_slot_ids, input_slot_ids, input_sources, input_metas, output_metas,
                                     scalar_args, scalar_tail, output_sources] = TraceEntry::run_indexes();
        content_hash_state = ::foundation::reflect::combine_ids(content_hash_state, op_record.schema_hash.raw());
        content_hash_state = ::foundation::reflect::combine_ids(content_hash_state, op_record.shape_hash.raw());
        content_hash_state = ::foundation::reflect::combine_ids(
            content_hash_state, (uint64_t{op_record.depth.raw()} << 32) | (uint64_t{op_record.num_outputs()} << 16)
                                    | uint64_t{op_record.num_inputs()});

        fold_tensors_(content_hash_state, op_record.run(input_metas), op_record.run(input_sources));
        fold_tensors_(content_hash_state, op_record.run(output_metas), op_record.run(output_sources));

        // A data slot folds zero for its value, because the computation reads
        // the value at run time (ScalarRole of Types.h).  A slot past the
        // inline slots has no role, and its value folds.
        content_hash_state =
            ::foundation::reflect::combine_ids(content_hash_state, static_cast<uint64_t>(op_record.num_scalar_args()));
        // The mask of a slot is each bit for a structural slot and no bit for
        // a data slot, so the fold has no branch.  The data bits run out
        // after the inline slots.
        uint32_t data_left = op_record.scalar_kinds.data_slots().bits();
        for (const int64_t scalar : op_record.run(scalar_args)) {
            const uint64_t structural_mask = uint64_t{data_left & 1u} - 1;
            content_hash_state =
                ::foundation::reflect::combine_ids(content_hash_state, static_cast<uint64_t>(scalar) & structural_mask);
            data_left >>= 1;
        }
        // The tags and the data slots, one step for the op.  Only the bits of
        // the slots below the count fold, so bits that no scalar owns cannot
        // move the hash.  At most five slots have a tag.  An op with no data
        // slot folds the word of its tags alone.
        const ScalarCount tagged =
            ScalarCount::check(::fixy::min(std::size_t{op_record.num_scalar_args()}, std::size_t{kScalarSlots}))
                .expect("the minimum is a count of the slots");
        content_hash_state = ::foundation::reflect::combine_ids(content_hash_state,
                                                                uint64_t{op_record.scalar_kinds.first(tagged).bits()});
        // The tail: the position and the kind byte (the tag and the role) of
        // each scalar, the value of a length, which the guard word folds too,
        // and the count of the tensors with no record.  The value of a data
        // scalar does not fold, as for a data slot, and the digest slot folds
        // the value of a structural scalar.  Only an op whose entry overflows,
        // that has two or more lists, or with a tensor that has no record has
        // a tail, so an op with no tail folds nothing more.
        const ::fixy::View<const ScalarTailSlot> tail = op_record.run(scalar_tail);
        if (tail.size() != 0) [[unlikely]] {
            content_hash_state = ::foundation::reflect::combine_ids(content_hash_state, uint64_t{tail.size()});
            for (const ScalarTailSlot& slot : tail) {
                content_hash_state = ::foundation::reflect::combine_ids(
                    content_hash_state, (uint64_t{slot.position} << 8) | uint64_t{tail_kind_byte(slot.tag, slot.role)});
                if (slot.role == TailRole::LENGTH || slot.role == TailRole::LEFT_OUT)
                    content_hash_state =
                        ::foundation::reflect::combine_ids(content_hash_state, ::fixy::bit_cast<uint64_t>(slot.value));
            }
        }
    }

    // The contribution of one tensor of an op, an input or an output: one step
    // with the word of its metadata and its source.  Each tensor of an entry
    // folds through this function, so a tensor has one form in the hash on each
    // path.
    [[gnu::always_inline]] static void fold_tensor_(uint64_t& content_hash_state, const TensorMeta& meta,
                                                    StorageSource source) noexcept {
        content_hash_state = ::foundation::reflect::combine_ids(
            content_hash_state, pack_tensor_word(meta, detail::dim_hash_simd_det(meta), source));
    }

    // The contribution of the tensors of one side of an op, in their order.  The
    // two views hold one count.  Linear in the tensors.
    [[gnu::always_inline]] static void fold_tensors_(uint64_t& content_hash_state, ::fixy::View<const TensorMeta> metas,
                                                     ::fixy::View<const StorageSource> sources) noexcept {
        for (std::size_t position = 0; position < metas.size(); ++position) {
            fold_tensor_(content_hash_state,
                         *metas.get(position).expect("the arrays of a side of an op hold one count"),
                         *sources.get(position).expect("the arrays of a side of an op hold one count"));
        }
    }

    // The golden-ratio constant, matching the seed every other fold in this
    // header starts from.  It is deliberately not shared with them: each
    // fold is its own format, and a fold that adopted this name would tie
    // its format to this one.
    static constexpr uint64_t kSeed = 0x9E3779B97F4A7C15ULL;

    uint64_t state_ = kSeed;
};

// The content hash of ops under no numerical recipe.
[[nodiscard, gnu::pure]] inline ContentHash compute_content_hash(::fixy::View<const TraceEntry> ops) noexcept {
    ContentHashFold fold{ContentHashFold::NoRecipe{}};
    for (const TraceEntry& op_record : ops) {
        fold.fold(op_record);
    }
    return fold.finish();
}

// The content hash of ops under the numerics policy of a run, as the
// background pipeline folds it while it builds a region.
[[nodiscard, gnu::pure]] inline ContentHash compute_content_hash(::fixy::View<const TraceEntry> ops,
                                                                 FoldableNumericsHash numerics) noexcept {
    ContentHashFold fold{numerics};
    for (const TraceEntry& op_record : ops) {
        fold.fold(op_record);
    }
    return fold.finish();
}

// The content hash of ops under one numerical recipe, whose hash
// compute_recipe_hash gives.
[[nodiscard, gnu::pure]] inline ContentHash compute_content_hash(::fixy::View<const TraceEntry> ops,
                                                                 FoldableRecipeHash recipe) noexcept {
    ContentHashFold fold{recipe};
    for (const TraceEntry& op_record : ops) {
        fold.fold(op_record);
    }
    return fold.finish();
}

// The hash of the recipe that a fold covers, or no recipe.  A function that
// takes it has no default for it, so a caller states the choice: ::fixy::none
// for a producer that selects no numerics.  The hash of a recipe of a pool is
// compute_recipe_hash of the recipe.
using RecipeChoice = ::fixy::Option<FoldableRecipeHash>;

// The schema of the first op, or the zero schema for no ops.  A region keeps
// it as first_op_schema.
[[nodiscard, gnu::pure]] inline SchemaHash first_op_schema_of(::fixy::View<const TraceEntry> ops) noexcept {
    for (const TraceEntry& first : ops) {
        return first.schema_hash;
    }
    return SchemaHash{};
}

// The hash of the content of a node, with no continuation.  Each kind returns its
// own hash.  A terminal node has no content, so the caller does not ask for it.
// The function is a part of its one caller, so it does not change what GCC puts
// into the callers of the caller.
[[nodiscard, gnu::pure, gnu::always_inline]] inline uint64_t compute_own_hash(TraceNode& node) noexcept {
    switch (node.kind) {
        case TraceNodeKind::REGION:
            return node.expect_region()->content_hash.raw();
        case TraceNodeKind::BRANCH: {
            const DagRef<BranchNode> branch = node.expect_branch();
            uint64_t own_hash = ::foundation::reflect::fmix64(::fixy::hash(branch->guard).raw());
            for (const BranchNode::Arm& arm : branch->arms()) {
                own_hash ^= ::foundation::reflect::fmix64(arm.resolved_target().merkle_hash.raw());
                own_hash *= 0x9E3779B97F4A7C15ULL;
            }
            return own_hash;
        }
        case TraceNodeKind::LOOP: {
            const DagRef<LoopNode> loop = node.expect_loop();
            // The salts keep a loop from hashing the same as a region with
            // the same content.  Mixing is fmix64 and XOR, which survives a
            // zero feedback or termination component: fmix64 is a permutation
            // and has no absorbing value.
            constexpr uint64_t kLoopSalt = 0x4C4F4F504E4F4445ULL;  // "LOOPNODE"
            constexpr uint64_t kFbSalt = 0x6665656462616B00ULL;  // "feedbak\0"
            return ::foundation::reflect::fmix64(loop->body_content_hash.raw() ^ kLoopSalt)
                 ^ ::foundation::reflect::fmix64(feedback_signature(loop->feedback_edges.view()) ^ kFbSalt)
                 ^ loopterm_hash(*loop);
        }
        case TraceNodeKind::TERMINAL:
        default:
            ::fixy::unreachable();
    }
}

[[nodiscard, gnu::pure]] inline MerkleHash compute_merkle_hash(TraceNode& node) noexcept {
    if (node.kind == TraceNodeKind::TERMINAL) return MerkleHash{};
    uint64_t merkle_hash_state = compute_own_hash(node);
    for (const DagRef<TraceNode>& continuation : node.next)
        merkle_hash_state = ::foundation::reflect::fmix64(merkle_hash_state ^ continuation->merkle_hash.raw());

    return MerkleHash{merkle_hash_state};
}

// Content hash for one kernel that fuses every arm of a branch.  Pure is
// sound: the guard and the arms' content hashes are fixed at construction.
[[nodiscard, gnu::pure]] inline ContentHash branched_content_hash(BranchNode const& branch) noexcept {
    uint64_t branched_hash_state = ::foundation::reflect::fmix64(::fixy::hash(branch.guard).raw());
    for (const BranchNode::Arm& arm : branch.arms()) {
        for (const DagRef<RegionNode const>& region : arm.resolved_target().as_region()) {
            branched_hash_state ^= ::foundation::reflect::fmix64(region->content_hash.raw());
            branched_hash_state *= 0x9E3779B97F4A7C15ULL;
        }
    }
    return ContentHash{::foundation::reflect::fmix64(branched_hash_state)};
}

// Builds a node of the DAG: a Node with each field at its default, in the
// arena of the frame, as a FrameRef of the frame.  The arena gives the build
// key to the constructor of the node, so each node lives in a DAG arena.  The
// pack refuses each explicit argument after the node, so no caller names the
// brand of the frame.
template <DagNodeType Node, class... Refused, class Fresh>
    requires(sizeof...(Refused) == 0)
[[nodiscard]] DagFrameRef<Node, Fresh> mint_dag_node(::foundation::effects::Alloc a, DagFrame<Fresh>& frame) noexcept {
    return frame.template make<Node>(a);
}

// A run of count ops in the arena of the frame, each with each field at its
// default.  The run builds each op in place, with no copy of an op.
// Complexity: O(count).
template <class Marker, class Fresh>
[[nodiscard]] DagFrameRun<TraceEntry, Fresh> make_op_run(Marker alloc, DagFrame<Fresh>& frame,
                                                         std::size_t count) noexcept {
    return frame.template build_array<TraceEntry>(alloc, ::fixy::ElementCount{count},
                                                  [](::fixy::RunStart) noexcept { return TraceEntry{}; });
}

// The op at position of a run of a frame, as the holder of a store of the
// frame: the doors of the arrays of an op take it.  A position at or past the
// count of the run ends the process.  Complexity: one compare.
template <class Fresh>
[[nodiscard]] ::foundation::core::FrameElement<TraceEntry, DagArena, Fresh> hold_op(DagFrameRun<TraceEntry, Fresh>& ops,
                                                                                    std::size_t position) noexcept {
    return ops.element(::fixy::RunStart{::fixy::ElementCount{position}})
        .expect("the run of the ops holds the op at the position");
}

// The ops are stored, not copied: they are a run of a DAG arena, which lives
// as long as the node.
//
// This overload hashes under no numerical recipe, which the recipe-taking
// overload further down is the counterpart to. The choice is visible in the
// signature the caller picks rather than in an argument the caller can leave
// out: a region hashed under the wrong numerics shares a kernel-cache slot
// with one hashed under the right ones, and the runtime would serve either
// kernel to either caller.
//
// The node and the ops are in the arena of the frame.  The run of the ops is
// a run of the frame, and a run of elements that are not const converts to it.
template <class Fresh>
[[nodiscard]] DagFrameRef<RegionNode, Fresh>
make_region(::foundation::effects::Alloc a, DagFrame<Fresh>& frame,
            std::type_identity_t<DagFrameRun<TraceEntry const, Fresh>> ops) noexcept {
    const DagFrameRef<RegionNode, Fresh> node = mint_dag_node<RegionNode>(a, frame);
    frame.store(node, &RegionNode::ops, ops);
    node->content_hash = compute_content_hash(ops.view());
    node->first_op_schema = first_op_schema_of(ops.view());
    // The store above writes the ops, so the check of their count is an
    // oracle of the test builds.
    CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, node->ops.size() == ops.size());
    CRUCIBLE_POST(node, ::foundation::decide::implies(ops.size() > 0u, node->content_hash.raw() != 0));
    return node;
}

// For a caller that has already folded the hash while streaming the ops under
// the numerics hash.  The node must come fresh from mint_dag_node.  The node
// and the ops are in the arena of the frame, as for make_region.
template <class Fresh>
void init_region_node(DagFrame<Fresh>& frame, std::type_identity_t<DagFrameRef<RegionNode, Fresh>> node,
                      std::type_identity_t<DagFrameRun<TraceEntry const, Fresh>> ops, ContentHash precomputed_hash,
                      FoldableNumericsHash numerics) noexcept {
    CRUCIBLE_PRE(::foundation::decide::is_non_zero(precomputed_hash) || ops.size() == 0);
    // A non-zero hash here means a second construction over a live node.
    CRUCIBLE_PRE(node->content_hash.raw() == 0);
    frame.store(node, &RegionNode::ops, ops);
    node->content_hash = precomputed_hash;
    node->numerics = numerics.value();
    node->first_op_schema = first_op_schema_of(ops.view());
    // The store and the write above state the ops and the hash, so the check
    // is an oracle of the test builds.
    CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                    node->ops.size() == ops.size() && node->content_hash == precomputed_hash);
}

// The hash of the recipe takes part in the content hash, and the node does not
// keep it, so a caller that needs the recipe later keeps it itself.  The
// overload above covers a region with no recipe.  The node and the ops are in
// the arena of the frame, as for the overload above.
template <class Fresh>
[[nodiscard]] DagFrameRef<RegionNode, Fresh> make_region(::foundation::effects::Alloc a, DagFrame<Fresh>& frame,
                                                         std::type_identity_t<DagFrameRun<TraceEntry const, Fresh>> ops,
                                                         FoldableRecipeHash recipe) noexcept {
    const DagFrameRef<RegionNode, Fresh> node = mint_dag_node<RegionNode>(a, frame);
    frame.store(node, &RegionNode::ops, ops);
    node->content_hash = compute_content_hash(ops.view(), recipe);
    node->first_op_schema = first_op_schema_of(ops.view());
    // The store above writes the ops, so the check of their count is an
    // oracle of the test builds.
    CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, node->ops.size() == ops.size());
    CRUCIBLE_POST(node, ::foundation::decide::implies(ops.size() > 0u, node->content_hash.raw() != 0));
    return node;
}

// The terminal node, in the arena of the frame: a bare node, whose kind is
// the own tag of the family.
template <class Fresh>
[[nodiscard]] DagFrameRef<TraceNode, Fresh> make_terminal(::foundation::effects::Alloc a,
                                                          DagFrame<Fresh>& frame) noexcept {
    return mint_dag_node<TraceNode>(a, frame);
}

// The body must be a complete sub-DAG ending in TERMINAL, and
// body_content_hash must already be folded from that body's region chain.
// The loop, its body and its edges are in the arena of the frame.
template <class Fresh>
[[nodiscard]] DagFrameRef<LoopNode, Fresh>
make_loop(::foundation::effects::Alloc a, DagFrame<Fresh>& frame,
          std::type_identity_t<DagFrameRef<TraceNode, Fresh>> body, ContentHash body_content_hash,
          std::type_identity_t<DagFrameRun<FeedbackEdge const, Fresh>> feedback, LoopTermKind term_kind,
          uint32_t repeat_count, float epsilon = 0.0f) noexcept {
    CRUCIBLE_PRE(feedback.size() <= ::fixy::max_of<uint16_t>);
    // A convergence distance is a finite number that cannot be negative, and
    // every bit of epsilon reaches the termination hash through a bit_cast,
    // so two loops that behave identically would otherwise hash differently.
    //
    // Spelled as a positive test rather than as the negation of its
    // complement.  `!(epsilon < 0.0f)` reads as the same predicate and is
    // not: every comparison against a NaN is false, so the negation is true
    // and a NaN epsilon passed.  It then reached the bit_cast, where NaN is
    // not one value but 2^24-2 of them, each hashing to a different
    // termination hash — so two loops that agree on everything, including on
    // having no usable threshold, would land in different cache slots.
    //
    // The finite test rejects the infinities on the same grounds: a threshold
    // of +Inf converges on the first iteration whatever the distance, which
    // is not a threshold, and a threshold of -Inf never converges.  The test
    // is fixy::fp::is_finite of the base.
    //
    // This is the third layer of misc/GUIDE.md §XII — an anonymous expression —
    // because neither layer above it reaches a float.  There is no Refined
    // predicate over floating point in the tree, and decide::non_negative is
    // constrained to std::integral, deliberately: on an integral type the
    // predicate has no NaN case to get wrong, which is the whole content of
    // this guard.  Lifting it is a one-name change once a second float
    // boundary wants the same test.
    CRUCIBLE_PRE(::fixy::fp::is_finite(epsilon));
    CRUCIBLE_PRE(epsilon >= 0.0f);
    // An UNTIL loop counts the iterations that were observed, and observing
    // convergence means running the body and measuring its output, so the
    // count is at least one.  Zero says the loop never ran, and replay walks
    // this count: a zero would replay the loop by skipping it, silently
    // producing the continuation's inputs from the body's un-run outputs.
    // A wrong answer is worse than a trap.
    //
    // REPEAT keeps zero, where it means what it says: run the body no times
    // and continue.
    CRUCIBLE_PRE(term_kind != LoopTermKind::UNTIL || repeat_count > 0u);
    const DagFrameRef<LoopNode, Fresh> node = mint_dag_node<LoopNode>(a, frame);
    frame.store(node, &LoopNode::body, body);
    node->body_content_hash = body_content_hash;
    frame.store(node, &LoopNode::feedback_edges, feedback);
    node->term_kind = term_kind;
    node->repeat_count = repeat_count;
    // Minus zero passes the test above and is the same threshold as zero, but
    // its bits differ, so the node holds plus zero for both.
    node->epsilon = epsilon > 0.0f ? epsilon : 0.0f;
    // The two stores and the writes above state the body, the edges, the
    // kind and the count, so the check is an oracle of the test builds.
    CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                    is_link_to(node->body.option(), *body) && node->feedback_edges.size() == feedback.size()
                        && node->term_kind == term_kind && node->repeat_count == repeat_count);
    return node;
}

// Children are recomputed first, because a node's hash folds in the hashes of
// its arms, its body and its continuation.
inline void recompute_merkle(TraceNode& node) {
    for (const DagRef<BranchNode>& branch : node.as_branch()) {
        for (BranchNode::Arm& arm : branch->arms())
            for (const DagRef<TraceNode>& target : arm.target)
                recompute_merkle(*target);
    }
    for (const DagRef<LoopNode>& loop : node.as_loop()) {
        for (const DagRef<TraceNode>& body : loop->body)
            recompute_merkle(*body);
    }
    for (const DagRef<TraceNode>& continuation : node.next)
        recompute_merkle(*continuation);

    node.merkle_hash = compute_merkle_hash(node);
}

// Appends the region of each node of the chain that starts at first, and of the
// arms and the bodies on it, to out.  The walk only reads the chain, and it stops
// when out is full.  It recurses into the arms and the bodies, so it takes out by
// reference.
template <std::size_t Capacity>
inline void collect_regions(TraceNode const& first, ::fixy::FixedList<DagRef<RegionNode const>, Capacity>& out) {
    for (const DagRef<TraceNode const> node :
         walk_trace(::fixy::Option<DagRef<TraceNode const>>::some(::fixy::to(first)))) {
        switch (node->kind) {
            case TraceNodeKind::REGION:
                if (out.append(node->expect_region()).is_err()) return;
                break;
            case TraceNodeKind::BRANCH: {
                for (BranchNode::Arm const& arm : node->expect_branch()->arms())
                    for (const DagRef<TraceNode const>& target : arm.target)
                        collect_regions(*target, out);
                break;
            }
            case TraceNodeKind::LOOP:
                for (const DagRef<TraceNode const>& body : node->expect_loop()->body)
                    collect_regions(*body, out);
                break;
            case TraceNodeKind::TERMINAL:
                break;  // not a stop condition here: the walk follows next
            default:
                ::fixy::unreachable();
        }
    }
}

// Returns the link to the first node of the shared suffix, or an empty link
// when the new ops and the existing continuation share no tail.
//
// The recipe is required rather than defaulted, and ::fixy::none is how a
// caller says it selects no numerics. The comparison below is between a hash
// folded here and a hash folded when the existing region was built, so the
// two have to be folded under the same recipe to be comparable at all. A
// defaulted parameter would let a caller that has a recipe omit it and get a
// silent stream of missed merges, every suffix looking distinct because the
// two sides folded different things.
[[nodiscard]] inline TraceLink find_merge_point(::fixy::View<const TraceEntry> new_ops, TraceLink existing_continuation,
                                                RecipeChoice const& recipe) {
    constexpr uint32_t MAX_REGIONS = 1024;
    // The regions at the start of the continuation, up to the first node of
    // a different kind, or up to MAX_REGIONS regions.
    ::fixy::FixedList<DagRef<RegionNode>, MAX_REGIONS> existing_regions{};

    for (const DagRef<TraceNode> node : walk_trace(existing_continuation)) {
        if (node->kind != TraceNodeKind::REGION) break;
        if (existing_regions.append(node->expect_region()).is_err()) break;
    }

    TraceLink merge{};
    uint32_t new_pos = static_cast<uint32_t>(new_ops.size());

    for (const DagRef<RegionNode>& region : existing_regions.reverse()) {
        if (new_pos == 0) break;
        const uint32_t region_ops = region->num_ops();
        if (new_pos < region_ops) break;

        const ::fixy::View<const TraceEntry> tail =
            new_ops.window(new_pos - region_ops, region_ops).expect("the tail of the new ops holds the region");
        const ContentHash new_hash =
            recipe.match([tail](FoldableRecipeHash chosen) noexcept { return compute_content_hash(tail, chosen); },
                         [tail]() noexcept { return compute_content_hash(tail); });

        if (new_hash != region->content_hash) break;
        TraceNode& merge_node = *region;
        merge = ::fixy::some(::fixy::to(merge_node));
        new_pos -= region_ops;
    }

    return merge;
}

// The node of a link, as const.  A walk that only reads takes it.
[[nodiscard]] inline ::fixy::Option<DagRef<TraceNode const>> read_link(TraceLink const& link) noexcept {
    return link.match(
        [](DagRef<TraceNode> const& node) noexcept { return ::fixy::some(DagRef<TraceNode const>{node}); },
        []() noexcept { return ::fixy::Option<DagRef<TraceNode const>>{}; });
}

// GuardEval is int64_t(const Guard&) and RegionExec is void(RegionNode
// const&).  A replay reproduces a recorded execution, so it only reads the
// DAG.
template <typename GuardEval, typename RegionExec>
[[nodiscard, gnu::flatten]] inline bool replay(TraceNode const& first, GuardEval&& eval_guard,
                                               RegionExec&& exec_region) {
    // The walk goes to the continuation of each node after its case.
    for (const DagRef<TraceNode const> node :
         walk_trace(::fixy::Option<DagRef<TraceNode const>>::some(::fixy::to(first)))) {
        switch (node->kind) {
            case TraceNodeKind::REGION: {
                exec_region(*node->expect_region());
                break;
            }

            case TraceNodeKind::BRANCH: {
                const DagRef<BranchNode const> branch = node->expect_branch();
                int64_t val = eval_guard(branch->guard);

                CRUCIBLE_FATAL_INVARIANT(branch->are_arms_sorted_by_value());

                ::fixy::Option<DagRef<TraceNode const>> arm{};
                {
                    const ::fixy::View<const BranchNode::Arm> arms = branch->arms();
                    uint32_t lo = 0, hi = branch->num_arms();
                    while (lo < hi) {
                        uint32_t mid = lo + (hi - lo) / 2;
                        // mid is in [lo, hi) and hi is the count of arms.
                        const BranchNode::Arm& mid_arm = *arms.get(mid).expect("mid is below the count of arms");
                        if (mid_arm.value < val)
                            lo = mid + 1;
                        else if (mid_arm.value > val)
                            hi = mid;
                        else {
                            arm = mid_arm.target.option();
                            break;
                        }
                    }
                }

                // An unseen guard value, or an arm with no target: the caller
                // falls back to recording.
                if (arm.is_none()) return false;

                for (const DagRef<TraceNode const>& target : arm)
                    if (!replay(*target, eval_guard, exec_region)) return false;
                break;
            }

            case TraceNodeKind::LOOP: {
                const DagRef<LoopNode const> loop = node->expect_loop();
                // Armed in release. An empty body does not fault: the loop
                // below makes no turn and reports a successful replay of a
                // body that never ran. A wrong answer is worse than a trap,
                // and this is a cold path, so the check stays in every build.
                CRUCIBLE_FATAL_INVARIANT(loop->body.is_some());
                // repeat_count drives both termination kinds, and epsilon
                // drives neither.  That is the DetSafe axiom, not an
                // omission: replay reproduces a recorded execution, and a
                // convergence test re-evaluated here would read the values
                // this run produced rather than the ones the recording saw.
                // Two replays of one trace could then take different numbers
                // of iterations, which is the property replay exists to
                // rule out.  So an UNTIL loop replays the count it observed,
                // and epsilon stays what it is everywhere else in this
                // header: part of the loop's identity, folded into the
                // termination hash so that two loops with different
                // thresholds are different computations and cannot share a
                // compiled kernel.
                //
                // Reading epsilon here is therefore a regression, and the
                // UNTIL loops of the epsilon case of test/test_merkle_loop.cpp
                // report it.
                //
                // An UNTIL count of zero cannot arrive: make_loop rejects it,
                // because it would skip the body and report success.
                CRUCIBLE_FATAL_INVARIANT(loop->term_kind != LoopTermKind::UNTIL || loop->repeat_count > 0u);
                for (uint32_t i = 0; i < loop->repeat_count; i++) {
                    for (const DagRef<TraceNode const>& body : loop->body.option())
                        if (!replay(*body, eval_guard, exec_region)) return false;
                }
                break;
            }

            case TraceNodeKind::TERMINAL:
                return true;

            default:
                ::fixy::unreachable();
        }
    }
    return true;
}

struct DagDiff {
    // The two nodes where the walks diverge.  An empty link is the end of a
    // chain.  The two links are empty when the two DAGs agree.
    TraceLink node_a{};
    TraceLink node_b{};
    uint32_t depth = 0;

    enum class Kind : uint8_t {
        IDENTICAL,
        KIND_MISMATCH,
        CONTENT_MISMATCH,
        BRANCH_MISMATCH,
        LOOP_MISMATCH,
        STRUCTURE_MISMATCH,  // one chain ends while the other continues
    } kind = Kind::IDENTICAL;
};

// Walks two DAGs in lockstep and reports the first divergence.  The walk is
// iterative along the next-chain, so a long trace cannot overflow the stack.
// Only arms and loop bodies recurse, and their depth is bounded.
[[nodiscard]] inline DagDiff dag_diff(TraceLink a, TraceLink b, uint32_t depth = 0) {
    // The diff at the first empty link: IDENTICAL with two empty links when
    // the two chains end together, and STRUCTURE_MISMATCH with the two links
    // when one chain goes on.
    const auto chain_end = [&a, &b, &depth]() noexcept -> DagDiff {
        if (a.is_none() && b.is_none()) return {::fixy::none, ::fixy::none, depth, DagDiff::Kind::IDENTICAL};
        return {a, b, depth, DagDiff::Kind::STRUCTURE_MISMATCH};
    };
    for (;;) {
        CRUCIBLE_LET_ELSE(node_a, TraceLink{a}, chain_end());
        CRUCIBLE_LET_ELSE(node_b, TraceLink{b}, chain_end());
        // Equal hashes mean the whole subtree below is equal.
        if (node_a->merkle_hash == node_b->merkle_hash)
            return {::fixy::none, ::fixy::none, depth, DagDiff::Kind::IDENTICAL};

        if (node_a->kind != node_b->kind) return {a, b, depth, DagDiff::Kind::KIND_MISMATCH};

        if (node_a->kind == TraceNodeKind::TERMINAL)
            return {::fixy::none, ::fixy::none, depth, DagDiff::Kind::IDENTICAL};

        if (node_a->kind == TraceNodeKind::REGION) {
            const DagRef<RegionNode> ra = node_a->expect_region();
            const DagRef<RegionNode> rb = node_b->expect_region();
            if (ra->content_hash != rb->content_hash) return {a, b, depth, DagDiff::Kind::CONTENT_MISMATCH};
            a = node_a->next.option();
            b = node_b->next.option();
            ++depth;
            continue;
        }

        if (node_a->kind == TraceNodeKind::BRANCH) {
            const DagRef<BranchNode> ba = node_a->expect_branch();
            const DagRef<BranchNode> bb = node_b->expect_branch();
            if (!::fixy::equal(ba->guard, bb->guard) || ba->arms().size() != bb->arms().size())
                return {a, b, depth, DagDiff::Kind::BRANCH_MISMATCH};
            for (auto [arm_a, arm_b] :
                 ba->arms().walk().try_zip(bb->arms().walk()).expect("the two branches hold one count of arms")) {
                if (arm_a->value != arm_b->value) return {a, b, depth, DagDiff::Kind::BRANCH_MISMATCH};
                DagDiff arm_diff = dag_diff(arm_a->target.option(), arm_b->target.option(), depth + 1);
                if (arm_diff.kind != DagDiff::Kind::IDENTICAL) return arm_diff;
            }
            a = node_a->next.option();
            b = node_b->next.option();
            ++depth;
            continue;
        }

        if (node_a->kind == TraceNodeKind::LOOP) {
            const DagRef<LoopNode> la = node_a->expect_loop();
            const DagRef<LoopNode> lb = node_b->expect_loop();
            if (la->body_content_hash != lb->body_content_hash || la->term_kind != lb->term_kind
                || la->repeat_count != lb->repeat_count
                || ::fixy::bit_cast<uint32_t>(la->epsilon) != ::fixy::bit_cast<uint32_t>(lb->epsilon))
                return {a, b, depth, DagDiff::Kind::LOOP_MISMATCH};
            if (!::fixy::equal(la->feedback_edges.view(), lb->feedback_edges.view()))
                return {a, b, depth, DagDiff::Kind::LOOP_MISMATCH};
            // The bodies agree on content, so compare their structure.
            DagDiff body_diff = dag_diff(la->body.option(), lb->body.option(), depth + 1);
            if (body_diff.kind != DagDiff::Kind::IDENTICAL) return body_diff;
            a = node_a->next.option();
            b = node_b->next.option();
            ++depth;
            continue;
        }

        return {a, b, depth, DagDiff::Kind::KIND_MISMATCH};
    }
}

// The count of the nodes of the chain that starts at the link, with the
// nodes of each arm and each body on it.
[[nodiscard]] inline uint32_t dag_node_count(TraceLink first) {
    uint32_t count = 0;
    for (const DagRef<TraceNode> node : walk_trace(first)) {
        ++count;
        switch (node->kind) {
            case TraceNodeKind::BRANCH: {
                for (BranchNode::Arm& arm : node->expect_branch()->arms())
                    count += dag_node_count(arm.target.option());
                break;
            }
            case TraceNodeKind::LOOP:
                count += dag_node_count(node->expect_loop()->body.option());
                break;
            case TraceNodeKind::REGION:
            case TraceNodeKind::TERMINAL:
                break;
            default:
                ::fixy::unreachable();
        }
    }
    return count;
}

}  // namespace crucible
