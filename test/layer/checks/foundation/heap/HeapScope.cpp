// The compile-time checks of foundation/heap/HeapScope.h.

#include <foundation/heap/HeapScope.h>

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/permissions/Permission.h>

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

}  // namespace foundation::heap
