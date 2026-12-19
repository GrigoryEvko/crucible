// The compile-time checks of foundation/alloc/SlabHeap.h.

#include <foundation/alloc/SlabHeap.h>

#include <foundation/alloc/Metadata.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::alloc {

// A slab heap is one link and its id, with three named padding bytes, so a
// HeapState holds the heap of a class in eight bytes.  A new heap is empty
// and holds its id.
static_assert(sizeof(SlabHeap) == 8 && sizeof(SlabLink) == 4 && sizeof(SlabHeapId) == 1);
static_assert(SlabHeap{SlabHeapId{7}}.is_empty() && SlabHeap{SlabHeapId{7}}.min().is_none());
static_assert(SlabHeap{SlabHeapId{7}}.id() == SlabHeapId{7});

// A heap has no default constructor, so no heap has no id, and it does not
// copy or move, so no two roots name one tree.  No number converts to a heap.
static_assert(!std::is_default_constructible_v<SlabHeap> && !std::is_constructible_v<SlabHeap, std::uint8_t>);
static_assert(!std::is_copy_constructible_v<SlabHeap> && !std::is_move_constructible_v<SlabHeap>);
static_assert(!std::is_copy_assignable_v<SlabHeap> && !std::is_move_assignable_v<SlabHeap>);

// A row gives its heaps the ids from First on, one after the other.
inline constexpr SlabHeapRow<3> kRowCheck = slab_heap_row<SlabHeapId{5}, 3>();
static_assert(kRowCheck.heaps[0].id() == SlabHeapId{5} && kRowCheck.heaps[2].id() == SlabHeapId{7});
static_assert(sizeof(SlabHeapRow<3>) == 3 * sizeof(SlabHeap));
static_assert(slab_heap_row<SlabHeapId{255}, 1>().heaps[0].id() == SlabHeapId{255});

// A row of the id none, of no heap, or past the byte of the ids does not
// compile.
template <SlabHeapId First, std::size_t Count>
concept BuildsRow = requires { slab_heap_row<First, Count>(); };
static_assert(!BuildsRow<SlabHeapId::none, 1> && !BuildsRow<SlabHeapId{1}, 0> && !BuildsRow<SlabHeapId{200}, 57>);
static_assert(BuildsRow<SlabHeapId{200}, 56>);

// The view of the slab records of a window is one word, which a call passes
// in a register: the copy and the destructor are trivial.  The assignments
// are not, so std::bit_cast builds no view from bytes.
static_assert(sizeof(SlabView) == 8 && std::is_trivially_copy_constructible_v<SlabView>);
static_assert(std::is_trivially_destructible_v<SlabView> && !std::is_trivially_copyable_v<SlabView>);
static_assert(SlabView{}.is_empty());

// Each door of a slab heap takes a Built or a proof, so no number reaches a
// record.  An insert takes only a detached slab, by move: no link, no Built
// and no named proof.
template <class Argument>
concept InsertTakes = requires(SlabHeap& heap, SlabView records, Argument&& argument) {
    heap.insert(records, static_cast<Argument&&>(argument));
};

static_assert(!std::is_constructible_v<SlabBuilt, std::uint32_t>);
static_assert(!InsertTakes<SlabLink> && !InsertTakes<SlabBuilt> && !InsertTakes<DetachedSlab&>);
static_assert(InsertTakes<DetachedSlab>);

// A detached slab is the one name of a slab in no heap: it does not copy and
// does not assign, only the doors of SlabHeap build it, and its bytes come
// from no bit cast.  It moves, so a door gives it back by value.
static_assert(!std::is_copy_constructible_v<DetachedSlab> && !std::is_copy_assignable_v<DetachedSlab>);
static_assert(std::is_nothrow_move_constructible_v<DetachedSlab> && !std::is_move_assignable_v<DetachedSlab>);
static_assert(!std::is_constructible_v<DetachedSlab, SlabBuilt> && !std::is_default_constructible_v<DetachedSlab>);
static_assert(!std::is_trivially_copyable_v<DetachedSlab> && !std::is_aggregate_v<DetachedSlab>);
static_assert(sizeof(DetachedSlab) == sizeof(SlabBuilt));

// A pop gives an Option of a proof, and a remove and the record mint give a
// proof.
static_assert(std::is_same_v<decltype(std::declval<SlabHeap&>().pop_min(SlabView{})), core::Option<DetachedSlab>>);
static_assert(std::is_same_v<decltype(SlabHeap::prove_detached(SlabView{}, std::declval<SlabBuilt>())), DetachedSlab>);

}  // namespace foundation::alloc
