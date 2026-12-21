// The body of update of a HeapArray gets a copy of the element that ends
// with the call, and it keeps a Ref of the copy in a variable that it
// captures by reference.  The Ref names the frame of the door after the call.
// The store twin of the door (StoringBody of foundation/core/DoorGates.h)
// refuses the body with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

int main() {
    core::HeapArray<int> values =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<2>(), 7);
    core::Option<core::Ref<int>> kept{core::none};
    values.update(0, [&kept](int& value) noexcept { kept = core::some(core::erase_brand(core::to(value))); });
    return kept.is_some() ? 0 : 1;
}
