// A body of the element door of a keyed holder of a FixedArray keeps a Ref of
// its element in a variable that it captures by reference.  The Ref outlives
// the door, so a later door of the holder can write the element while the Ref
// names it.  The store twin of the door (StoringBody of
// foundation/core/DoorGates.h) refuses the body with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Ref.h>

namespace core = ::foundation::core;

int main() {
    auto holder = core::mint_keyed(core::fixed_array_owner<int, 2>);
    core::Option<core::Ref<int>> kept{core::none};
    holder.with_element(core::index<0>(),
                        [&kept](int& value) noexcept { kept = core::some(core::erase_brand(core::to(value))); });
    return kept.is_some() ? 0 : 1;
}
