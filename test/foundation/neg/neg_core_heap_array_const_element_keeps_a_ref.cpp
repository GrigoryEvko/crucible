// An arm of the element door with_element of a const HeapArray keeps a Ref of
// the const element in a variable that it captures by reference.  The Ref
// outlives the door, so a move or an end of the array leaves it on freed
// storage.  The store twin of the door (ArmsStoreNoBorrowOutside of
// foundation/core/DoorGates.h) refuses the arms with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

int main() {
    core::HeapArray<int> const values =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<2>(), 7);
    core::Option<core::Ref<int const>> kept{core::none};
    values.with_element(
        0, [&kept](int const& value) noexcept { kept = core::some(core::erase_brand(core::to(value))); },
        [] noexcept {});
    return kept.is_some() ? 0 : 1;
}
