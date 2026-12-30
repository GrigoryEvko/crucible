// The compile-time checks of foundation/heap/HeapScope.h.

#include <foundation/heap/HeapScope.h>

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Demand.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Storage.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <type_traits>

namespace foundation::heap {

namespace heap_scope_check {

struct Brand final {};

using Block = LocalBlock<alloc::SizeClass::constant<1>(), Brand>;
using Scope = HeapScope<Brand>;

}  // namespace heap_scope_check

// A block is one address word.  It is linear, it moves with no throw, and it
// does not copy.
static_assert(sizeof(heap_scope_check::Block) == 8);
static_assert(linear::is_linear_v<heap_scope_check::Block>);
static_assert(!std::is_copy_constructible_v<heap_scope_check::Block>);
static_assert(std::is_nothrow_move_constructible_v<heap_scope_check::Block>);

// A block owes its consume: the release is its one consumer, and the drop
// door does not end it.
static_assert(linear::owes_consume_at_end(^^heap_scope_check::Block));
static_assert(!linear::DroppableLinear<heap_scope_check::Block>);

// A move empties the source, so it is not trivial.
static_assert(!std::is_trivially_move_constructible_v<heap_scope_check::Block>
              && !std::is_trivially_move_assignable_v<heap_scope_check::Block>);

// The place of a scope opens the mints of a placed owner and no mint that asks for
// the allocation capability.  Its right is one word.
using Place = HeapPlace<heap_scope_check::Brand>;
static_assert(core::StoragePlace<Place> && !core::AllocationCapability<Place>);
static_assert(sizeof(core::detail::PlaceRight<Place>) == sizeof(void*));
static_assert(!std::is_default_constructible_v<Place> && !std::is_trivially_copyable_v<Place>);

// A local box is one address, as a Box of the heap.  It stays on its thread, and so
// does each value that holds or names one: an Option, a Hole of its block, and a
// const reference.  A Box of the heap with the same object moves.
using LocalInt = LocalBox<int, heap_scope_check::Brand>;
static_assert(sizeof(LocalInt) == sizeof(void*) && std::is_nothrow_move_constructible_v<LocalInt>);
static_assert(!std::is_copy_constructible_v<LocalInt>);
static_assert(transfer::Sendable<core::Box<int>> && !transfer::Sendable<LocalInt>);
static_assert(!transfer::Sendable<core::Option<LocalInt>>);
static_assert(!transfer::Sendable<core::Hole<sizeof(int), alignof(int), Place>>);
static_assert(!transfer::Shareable<LocalInt> && !transfer::Sendable<Place>);

// The brand of the scope is a part of the type of the box.  So no local box converts
// to a Box of the heap or to a box of a different scope, or back.
struct OtherBrand final {};
static_assert(!std::is_constructible_v<core::Box<int>, LocalInt> && !std::is_constructible_v<LocalInt, core::Box<int>>);
static_assert(!std::is_constructible_v<LocalInt, LocalBox<int, OtherBrand>>);
static_assert(!std::is_assignable_v<LocalInt&, LocalBox<int, OtherBrand>>);
static_assert(!core::LeavesScope<LocalInt, heap_scope_check::Brand>);
static_assert(!core::LeavesScope<core::Option<LocalInt>, heap_scope_check::Brand>);

// A scope lives in the frame of its mint: it does not copy or move.
static_assert(!std::is_copy_constructible_v<heap_scope_check::Scope>);
static_assert(!std::is_move_constructible_v<heap_scope_check::Scope>);

// The doors take each class of the heap, 1 to 64, the slabs and the large
// runs, and a block of each class is one address word.
static_assert(sizeof(LocalBlock<alloc::SizeClass::constant<53>(), heap_scope_check::Brand>) == 8);
static_assert(sizeof(LocalBlock<alloc::SizeClass::constant<64>(), heap_scope_check::Brand>) == 8);

// The tag of the owner declares an empty row, so its mints take no context,
// and it names its scope door, so the scope mint gives its permission on the
// scope brand of a call of mint_heap_scope.
static_assert(permissions::has_permission_row(^^heap_tag::Owner));
static_assert(permissions::permission_row_empty(^^heap_tag::Owner));
static_assert(permissions::ScopeMintableTag<heap_tag::Owner>);
static_assert(permissions::ScopePermissionArgs<heap_tag::Owner, heap_scope_check::Brand>);
static_assert(!permissions::ScopePermissionArgs<heap_tag::Owner, brand::DefaultBrand>);

// The body of the scope mint holds no linear value by value: the mint calls
// it, and a call is no consume.
using HoldsBlockBody =
    decltype([held = std::declval<heap_scope_check::Block>()](heap_scope_check::Scope&) noexcept { return 0; });
using HoldsNoBlockBody = decltype([](heap_scope_check::Scope&) noexcept { return 0; });
static_assert(CanMintHeapScope<heap_scope_check::Brand, HoldsNoBlockBody>);
static_assert(!CanMintHeapScope<heap_scope_check::Brand, HoldsBlockBody>);

// The mint refuses a body that can store a borrow outside the scope, such as a
// body with a reference to an Option of a View, and admits the same body with a
// reference to a count (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
template <class Kept>
struct KeepsByReference final {
    Kept& kept;
    int operator()(heap_scope_check::Scope&) const noexcept { return 0; }
};
static_assert(!CanMintHeapScope<heap_scope_check::Brand, KeepsByReference<core::Option<core::View<int const>>>>);
static_assert(CanMintHeapScope<heap_scope_check::Brand, KeepsByReference<int>>);

// A block of an open scope is memory of the heap too, so the bound of its Box counts it.
static_assert(alloc::most_memory_of<core::Box<std::uint64_t, Place>>()
              == alloc::most_memory_of<core::Box<std::uint64_t>>());
static_assert(alloc::most_memory_of<core::Box<std::uint64_t, Place>>().heap.raw() >= sizeof(std::uint64_t));

}  // namespace foundation::heap
