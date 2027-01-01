// The compile-time checks of foundation/alloc/Root.h.

#include <foundation/alloc/Root.h>

#include <foundation/os/NumaNode.h>

#include <type_traits>

namespace foundation::alloc {

// The root has no destructor that runs at the end of the process, so no unit
// registers one and no end of the process unmaps the host window (the root).
static_assert(std::is_trivially_destructible_v<AllocRoot>);
static_assert(!std::is_copy_constructible_v<AllocRoot> && !std::is_copy_assignable_v<AllocRoot>);

// A constant expression builds the root, so a constinit variable of it runs
// no code at the start of the process.
namespace root_check {

inline constexpr bool kIsConstant = [] consteval {
    AllocRoot const root{};
    return root.window(kHostWindow).is_empty();
}();

}  // namespace root_check

static_assert(root_check::kIsConstant);

// The heap table: a slot of 20 KiB is five pages, and it holds the HeapState,
// the bin stacks and the boxes of its heap.  The slots of 65,532 heaps take
// 1.25 GiB of address space, and a step of 2 MiB holds 102 whole slots.
static_assert(kHeapSlotBytes == 5 * 4096);
static_assert(sizeof(HeapState) + kBinStackBytes <= kHeapSlotBytes);
static_assert(kHeapTableSlotsBytes == (std::size_t{5} << 28));
static_assert(kHeapTableStepBytes / kHeapSlotBytes == 102);

// The record table of the slots strides one slot, so the bin stacks of a heap
// lie in the tail of its HeapState, inside its slot.
static_assert(RecordView<HeapState, HeapSlotTag>::kStride == kHeapSlotBytes);
static_assert(RecordView<HeapState, HeapSlotTag>::kStride >= sizeof(HeapState) + kBinStackBytes);

// The node of a heap is the index of a NumaNodeId, so the orphan stacks hold
// one stack for each node that the base names.
static_assert(kHeapNodeCount == os::kMaxNumaNodes);
static_assert(std::is_same_v<HeapNode, os::NumaNodeId::index_type>);

// The state word of the root is one word that the cell holds as its own bits.
// The empty word is zero bytes, and ready holds the epoch 0, so the test of
// ready compares one word.  A start holds the epoch of its process (the init
// after a fork).
static_assert(sizeof(RootWord) == 8 && core::AtomicValue<RootWord>);
static_assert(RootWord{}.state() == RootState::empty && RootWord::ready().state() == RootState::ready);
static_assert(RootWord::ready().epoch() == os::ForkEpoch{0});
static_assert(RootWord::starting_in(os::ForkEpoch{7}).state() == RootState::starting);
static_assert(RootWord::starting_in(os::ForkEpoch{7}).epoch() == os::ForkEpoch{7});
static_assert(RootWord::starting_in(os::ForkEpoch{7}) != RootWord::starting_in(os::ForkEpoch{8}));
static_assert(RootWord::starting_in(os::ForkEpoch{0}) != RootWord{});

// The word of a child with a look due is ready for each reader but a take.
static_assert(RootWord::ready_with_look() != RootWord::ready());
static_assert(RootWord::ready_with_look().state() == RootState::ready && RootWord::ready_with_look().is_ready());
static_assert(RootWord::ready().is_ready() && !RootWord{}.is_ready());
static_assert(!RootWord::starting_in(os::ForkEpoch{0}).is_ready()
              && !RootWord::starting_in(os::ForkEpoch{7}).is_ready());

// The duty of a thread does not copy, move or start in bytes.
static_assert(!std::is_copy_constructible_v<ThreadHeapDuty> && !std::is_move_constructible_v<ThreadHeapDuty>);
static_assert(!std::is_default_constructible_v<ThreadHeapDuty>);
static_assert(!std::is_trivially_copyable_v<ThreadHeapDuty> && !std::is_implicit_lifetime_v<ThreadHeapDuty>);

}  // namespace foundation::alloc
