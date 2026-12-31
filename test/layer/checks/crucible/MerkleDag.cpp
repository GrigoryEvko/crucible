// The compile-time checks of crucible/MerkleDag.h.

#include <crucible/MerkleDag.h>

#include <crucible/TensorFields.h>
#include <fixy/concurrent/ErasedJob.h>
#include <foundation/Closure.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/FieldPairs.h>
#include <foundation/reflect/EnumPins.h>

#include <meta>
#include <type_traits>
#include <utility>

namespace crucible {

// A compiled kernel holds no state yet, and its definition holds the
// statement of its transfer facts.
static_assert(std::is_empty_v<CompiledKernel>, "a compiled kernel holds no state until the compute path gives it one");
static_assert(::foundation::transfer::holds_its_statement(^^CompiledKernel),
              "the definition of CompiledKernel holds the statement of its transfer facts");

// A region takes only a share of an arena of kernels.  A Ref of a kernel is no
// share, and a Ref of another brand, also of a DAG arena, and a Ref that names no
// owner do not convert to a KernelRef.
using RegionKernel = decltype(std::declval<RegionNode&>().compiled);
static_assert(std::is_same_v<RegionKernel, ::fixy::KeptSlot<CompiledKernel const, KernelArena>>);
static_assert(!std::is_convertible_v<KernelRef, KernelShare> && !std::is_constructible_v<KernelShare, KernelRef>);
static_assert(std::is_convertible_v<::fixy::Ref<CompiledKernel, KernelArena>, KernelRef>);
static_assert(!std::is_convertible_v<DagRef<CompiledKernel const>, KernelRef>);
static_assert(!std::is_convertible_v<::fixy::Ref<CompiledKernel const>, KernelRef>);
static_assert(sizeof(RegionKernel) == sizeof(void*), "the slot of a kernel takes one pointer");

// Each object of a DAG arena holds borrows of the DAG arenas, and a region owns a
// share of the arena of its kernel.  No borrow of a different arena goes into the
// DAG, so a DAG arena keeps no Ref of a kernel.
template <class Object>
constexpr bool dag_keeps = ::foundation::core::ArenaKeeps<Object, DagArena>;
static_assert(dag_keeps<TraceNode> && dag_keeps<RegionNode> && dag_keeps<BranchNode> && dag_keeps<LoopNode>);
static_assert(dag_keeps<TraceEntry> && dag_keeps<MemoryPlan> && dag_keeps<BranchNode::Arm>);
static_assert(!dag_keeps<KernelRef>);
static_assert(::foundation::core::HoldsKeptSlot<RegionNode> && !::foundation::core::HoldsKeptSlot<BranchNode>);
static_assert(!::foundation::core::ArenaKeeps<DagRef<TraceNode>, KernelArena>);
static_assert(!::foundation::core::ArenaKeeps<RegionNode, KernelArena>);
static_assert(!dag_keeps<::fixy::Ref<NumericalRecipe const, RecipeArena>>);

static_assert(sizeof(TensorSlot) == 40, "TensorSlot must be 40 bytes");
CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE_STRICT(TensorSlot);

static_assert(sizeof(MemoryPlan) == 48, "MemoryPlan must be 48 bytes — the on-disk format matches this layout");
// A plan holds its slots in a run slot of a frame, and a run slot does not
// copy or move, so a plan does not copy or move.  Only a store of a frame
// fills the slots.  A plan lives in an arena, which ends no object.
static_assert(std::is_trivially_destructible_v<MemoryPlan>, "an arena ends no MemoryPlan");
static_assert(std::is_standard_layout_v<MemoryPlan>, "MemoryPlan must be standard-layout");
static_assert(std::is_same_v<decltype(std::declval<MemoryPlan&>().slots),
                             ::foundation::core::FrameRunSlot<TensorSlot const, DagArena>>);
static_assert(!std::is_copy_constructible_v<MemoryPlan> && !std::is_move_constructible_v<MemoryPlan>
              && !std::is_copy_assignable_v<MemoryPlan> && !std::is_move_assignable_v<MemoryPlan>);
static_assert(
    !std::is_assignable_v<decltype((std::declval<MemoryPlan&>().slots)), ::fixy::ArenaRun<TensorSlot const, DagArena>>,
    "only a store of a frame fills the slots of a plan");

// The arrays of an entry are a run-set slot of a frame: one ArenaRunSet of eight
// pointers and four counts, 72 bytes.  The four hashes take 32 bytes and the small
// fields take 8, so the entry takes 112 bytes.  The seventh run is
// the tail of the op (crucible/ScalarTail.h), and the eighth one holds the sources
// of the outputs (StorageSource of crucible/Types.h).  The slot does not
// copy or move, so an entry does not copy or move, and a run of entries
// builds each entry in place.  Only a store of the frame of the entry fills
// the slot, so the doors of the arrays take the frame and a holder of the
// entry, and a plain entry is no holder.  An arena ends no entry.
static_assert(sizeof(TraceEntry) == 112, "TraceEntry must be 112 bytes: the replay reads one entry for each op");
static_assert(std::is_trivially_destructible_v<TraceEntry>, "an arena ends no TraceEntry");
static_assert(std::is_nothrow_default_constructible_v<TraceEntry>, "a run of entries builds each entry in place");
static_assert(!std::is_copy_constructible_v<TraceEntry> && !std::is_move_constructible_v<TraceEntry>
              && !std::is_copy_assignable_v<TraceEntry> && !std::is_move_assignable_v<TraceEntry>);

// The content hash of a region reads each field of an op, of a tensor, of a scalar of a
// tail and of a region, or a list names the field with the reason.
static_assert(::foundation::core::pairs_each_field<OpHashFacts, TraceEntry::HashRule, TraceEntry>());
static_assert(::foundation::core::pairs_each_field<TensorHashFacts, TensorHashRule, TensorMeta>());
static_assert(::foundation::core::pairs_each_field<TailHashFacts, TailHashRule, ScalarTailSlot>());
static_assert(::foundation::core::pairs_each_field<RegionHashFacts, RegionHashRule, RegionNode>());
static_assert((kHashedTensorBits | kTensorBitsLeftOut) == meta_flags::KNOWN_BITS
                  && (kHashedTensorBits & kTensorBitsLeftOut) == 0,
              "each known flag of a tensor is in the content hash or in the list of those that it leaves out");

static_assert(sizeof(Guard) == 12, "Guard must be 12 bytes");
CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE_STRICT(Guard);

// A node holds the link to its continuation, and a link refuses a byte copy,
// so a node is not trivially copyable.  An arena ends no node.
static_assert(sizeof(TraceNode) == 24, "TraceNode must be 24 bytes");
static_assert(std::is_trivially_destructible_v<TraceNode>, "an arena ends no TraceNode");

// The slot of the plan of a region takes the one pointer of its link, so the
// region keeps its 88 bytes.  Only a store of a frame fills the slot, and a
// read gives a PlanLink.  An arena ends no region.
static_assert(sizeof(PlanLink) == sizeof(void*), "a link to a plan takes one pointer");
static_assert(std::is_same_v<PlanSlot, ::foundation::core::FrameLink<MemoryPlan const, DagArena>>);
static_assert(std::is_same_v<decltype(std::declval<RegionNode&>().plan), PlanSlot>);
static_assert(sizeof(PlanSlot) == sizeof(void*), "the slot of a plan takes the one pointer of its link");
static_assert(!std::is_assignable_v<PlanSlot&, PlanLink>, "only a store of a frame fills the slot of a plan");
static_assert(std::is_same_v<decltype(std::declval<RegionNode const&>().plan.option()), PlanLink>);
static_assert(sizeof(RegionNode) == 88, "RegionNode must be 88 bytes — the persisted layout matches this");
static_assert(std::is_trivially_destructible_v<RegionNode>, "an arena ends no RegionNode");

static_assert(sizeof(BranchNode) == 56, "BranchNode must be 56 bytes — the persisted layout matches this");

static_assert(sizeof(FeedbackEdge) == 4, "FeedbackEdge must be 4 bytes");
CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE(FeedbackEdge);

// The run of the feedback edges takes 16 bytes, so the node takes 72 and not
// one cache line.  An arena ends no node.
static_assert(sizeof(LoopNode) == 72, "LoopNode must be 72 bytes");
static_assert(std::is_trivially_destructible_v<LoopNode>, "an arena ends no LoopNode");

// Each node lives in a DAG arena: no node has a default constructor, a copy
// or a move, and its constructor takes the build key that only an arena of the
// DagArena tag builds.  So the class states the DagArena brand, and to(node)
// gives a Ref of that brand.
static_assert(!std::is_default_constructible_v<RegionNode> && !std::is_default_constructible_v<TraceNode>);
static_assert(!std::is_copy_constructible_v<RegionNode> && !std::is_move_constructible_v<RegionNode>);
static_assert(!std::is_copy_constructible_v<BranchNode> && !std::is_copy_constructible_v<LoopNode>);
static_assert(!std::is_copy_assignable_v<TraceNode> && !std::is_move_assignable_v<TraceNode>);
template <class Node>
constexpr bool has_brand_of_its_arena = std::is_same_v<decltype(::fixy::to(std::declval<Node&>())), DagRef<Node>>;
static_assert(has_brand_of_its_arena<TraceNode> && has_brand_of_its_arena<RegionNode>);
static_assert(has_brand_of_its_arena<BranchNode> && has_brand_of_its_arena<LoopNode const>);
static_assert(std::is_same_v<RegionNode::brand_type, DagArena> && std::is_same_v<LoopNode::brand_type, DagArena>);
static_assert(DagNodeType<TraceNode> && DagNodeType<RegionNode> && !DagNodeType<RegionNode const>
              && !DagNodeType<MemoryPlan>);

// The node classes are a class family with a tag (foundation/core/ClassFamily.h).
// TraceNode states it, and a node class inherits the alias but states no family
// of its own.  The kept parts of TraceNode list each node class, so each gate
// reads a reference of a node as a reach of the three node classes: the kernel
// slot of a region is a writer behind a reference of a TraceNode.
static_assert(::fixy::StatesClassFamily<TraceNode> && !::fixy::StatesClassFamily<RegionNode>);
static_assert(::fixy::FamilyMemberOf<RegionNode, TraceNode> && ::fixy::FamilyMemberOf<BranchNode, TraceNode>
              && ::fixy::FamilyMemberOf<LoopNode, TraceNode> && !::fixy::FamilyMemberOf<TraceNode, TraceNode>);
struct RefersNode {
    TraceNode& node;
};
static_assert(!::foundation::core::ReachesNoWriterOf<RefersNode, RegionKernel>);

// Each borrow of the DAG carries the DagArena brand, and the runs that a node
// borrows are runs of a DAG arena with the size of a View.
static_assert(std::is_same_v<TraceLink, ::fixy::Option<DagRef<TraceNode>>>);
static_assert(std::is_same_v<NodeLink, ::foundation::core::FrameLink<TraceNode, DagArena>>);
static_assert(sizeof(NodeLink) == sizeof(void*), "a link slot takes the one pointer of its link");
static_assert(!std::is_copy_constructible_v<NodeLink> && !std::is_move_constructible_v<NodeLink>
              && !std::is_copy_assignable_v<NodeLink> && !std::is_move_assignable_v<NodeLink>);
static_assert(!std::is_assignable_v<NodeLink&, TraceLink>, "only a store of a frame fills a link slot");
static_assert(std::is_same_v<decltype(std::declval<RegionNode&>().ops),
                             ::foundation::core::FrameRunSlot<TraceEntry const, DagArena>>);
static_assert(std::is_same_v<decltype(std::declval<BranchNode&>().arm_run), DagRunSlot<BranchNode::Arm>>);
static_assert(std::is_same_v<decltype(std::declval<LoopNode&>().feedback_edges), DagRunSlot<FeedbackEdge const>>);
static_assert(sizeof(DagRunSlot<TraceEntry const>) == sizeof(::fixy::View<TraceEntry const>),
              "a run slot takes the pointer and the count of its run");
static_assert(!std::is_copy_constructible_v<DagRunSlot<TraceEntry const>>
                  && !std::is_assignable_v<DagRunSlot<TraceEntry const>&, ::fixy::ArenaRun<TraceEntry const, DagArena>>,
              "only a store of a frame fills a run slot");
static_assert(sizeof(::fixy::ArenaRun<TraceEntry const, DagArena>) == sizeof(::fixy::View<TraceEntry const>));
static_assert(!std::is_constructible_v<::fixy::ArenaRun<TraceEntry const, DagArena>, ::fixy::View<TraceEntry const>>);

// An arm holds its target as a NodeLink, so a const arm gives its target
// only as const.  An arm does not copy or move, and an arena builds a run of
// arms with build_array.
static_assert(sizeof(BranchNode::Arm) == 16, "an arm holds its value and the one pointer of its link");
static_assert(!std::is_copy_constructible_v<BranchNode::Arm> && !std::is_move_constructible_v<BranchNode::Arm>
              && !std::is_constructible_v<BranchNode::Arm, BranchNode::Arm&>);
static_assert(!std::is_copy_assignable_v<BranchNode::Arm> && !std::is_move_assignable_v<BranchNode::Arm>);
static_assert(std::is_same_v<decltype(std::declval<BranchNode::Arm const&>().target.option()),
                             ::fixy::Option<DagRef<TraceNode const>>>);
static_assert(std::is_same_v<decltype(std::declval<BranchNode::Arm const&>().resolved_target()), TraceNode const&>);
static_assert(std::is_same_v<decltype(std::declval<BranchNode::Arm&>().target.option()), TraceLink>);

// A region of the pipeline does not change after its publication, so two
// threads can read one through a reference to const.  The pin holds each part
// that a reader reaches: the continuation through a const link slot, the ops and
// the plan as const, the runs of each op as const, and the kernel as a
// compiled kernel of const, whose statement MerkleDag.h gives.
static_assert(::foundation::transfer::Shareable<RegionNode const>);
static_assert(::foundation::transfer::Shareable<TraceEntry const>
              && ::foundation::transfer::Shareable<MemoryPlan const>);

// Two halves of a join walk one graph through const nodes: no half can publish a kernel,
// so no half waits for one (rule 13 of foundation/Closure.h).  A half that can publish is
// refused.
template <class Node>
struct WalksFrom {
    Node& node;
    void operator()() const noexcept {}
};
template <class Node>
consteval bool can_half_walk() {
    return ::foundation::closure::check_closure(^^WalksFrom<Node>, ::fixy::concurrent::join_half_policy, "join")
        .is_admitted();
}
static_assert(can_half_walk<TraceNode const>() && can_half_walk<RegionNode const>());
static_assert(can_half_walk<BranchNode const>() && can_half_walk<LoopNode const>());
static_assert(!can_half_walk<TraceNode>() && !can_half_walk<RegionNode>());

// The compare of two iterations leaves out only what the content hash leaves out
// (crucible/RegionBase.h).  Two equal iterations have one region, so they must have one name.
// A field that a person adds to a list of the compare, and that the hash reads, stops the build.
template <class HashRule, std::meta::info... Fields>
[[nodiscard]] consteval bool does_hash_leave_out(::foundation::core::LeftOut<Fields...> /*compare*/) {
    return (::foundation::core::keeps_field_out<HashRule>(Fields) && ...);
}
static_assert(does_hash_leave_out<TensorHashRule>(ChangesEachIteration{}));
static_assert(does_hash_leave_out<TraceEntry::HashRule>(TraceEntry::IterationRule::left_out{}));
static_assert(!does_hash_leave_out<TensorHashRule>(::foundation::core::LeftOut<^^TensorMeta::dtype>{}));

// The guard hash, the merkle hash of a loop and the header of a serialized
// node fold the values of these enums.  A value pin holds each value and lets
// a rename pass.
namespace merkle_dag_pins {
namespace fr = ::foundation::reflect;
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<Guard::Kind>, 5>{
    {Guard::Kind::SHAPE_DIM, 0},
    {Guard::Kind::SCALAR_VALUE, 1},
    {Guard::Kind::DTYPE, 2},
    {Guard::Kind::DEVICE, 3},
    {Guard::Kind::OP_SEQUENCE, 4}}));
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<TraceNodeKind>, 4>{
    {TraceNodeKind::REGION, 0}, {TraceNodeKind::BRANCH, 1}, {TraceNodeKind::LOOP, 2}, {TraceNodeKind::TERMINAL, 3}}));
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<LoopTermKind>, 2>{
    {LoopTermKind::REPEAT, 0}, {LoopTermKind::UNTIL, 1}}));
}  // namespace merkle_dag_pins

}  // namespace crucible
