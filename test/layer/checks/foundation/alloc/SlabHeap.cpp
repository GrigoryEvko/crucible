// The compile-time checks of foundation/alloc/SlabHeap.h.

#include <foundation/alloc/SlabHeap.h>

#include <foundation/alloc/Metadata.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// The root of a slab heap is one link, so a HeapState holds one root for each
// class in four bytes.  A new heap is empty.
static_assert(sizeof(SlabHeap) == 4 && sizeof(SlabLink) == 4);
static_assert(SlabHeap{}.is_empty() && SlabHeap{}.min().is_none());

// The view of the slab records of a window is one word, which a call passes
// in a register: the copy and the destructor are trivial.  The assignments
// are not, so std::bit_cast builds no view from bytes.
static_assert(sizeof(SlabView) == 8 && std::is_trivially_copy_constructible_v<SlabView>);
static_assert(std::is_trivially_destructible_v<SlabView> && !std::is_trivially_copyable_v<SlabView>);
static_assert(SlabView{}.is_empty());

// Each door of a slab heap takes a Built or gives a link, so no number
// reaches a record.
static_assert(!std::is_invocable_v<decltype(&SlabHeap::insert), SlabHeap&, SlabView, SlabLink>);
static_assert(!std::is_constructible_v<SlabBuilt, std::uint32_t>);

}  // namespace foundation::alloc
