// The body of the element door with_element of a const FixedArray keeps a Ref
// of the const element in a variable that it captures by reference.  The Ref
// outlives the door, so a move or an end of the array leaves it on storage
// that no element holds.  The store twin of the door (StoringBody of
// foundation/core/DoorGates.h) refuses the body with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace core = ::foundation::core;

int main() {
    core::FixedArray<int, 2> const values{1, 2};
    core::Option<core::Ref<int const>> kept{core::none};
    values.with_element(core::index<0>(),
                        [&kept](int const& value) noexcept { kept = core::some(core::erase_brand(core::to(value))); });
    return kept.is_some() ? 0 : 1;
}
