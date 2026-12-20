// The element door with_element of a const HeapArray refuses arms that give
// a Ref of the element that the door lends to read.
//
// Violation: on_some returns a Ref of the element.  The Ref would outlive
// the frame, and a later write of the array could end the element.
//
// Expected diagnostic: HoldsNoBorrow of foundation/core/Choice.h refuses the
// result of the arms, which holds an address.  Thus the call finds no door
// with_element.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

int main() {
    core::HeapArray<int> const values =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::ElementCount{2}, 7);
    auto const kept = values.with_element(
        0, [](int const& value) noexcept { return core::some(core::erase_brand(core::to(value))); },
        [] noexcept { return core::Option<core::Ref<int const>>{core::none}; });
    return kept.is_some() ? 0 : 1;
}
