// The body of the element door with_element of a FixedArray of Atomic cells
// keeps a Ref of the element in a variable that it captures by reference.
// The Ref outlives the door, so a move or an end of the array leaves it on
// storage that no element holds.  The store twin of the door (StoringBody of
// foundation/core/DoorGates.h) refuses the body with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace core = ::foundation::core;

int main() {
    core::FixedArray<core::Atomic<int>, 2> cells{};
    core::Option<core::Ref<core::Atomic<int>>> kept{core::none};
    cells.with_element(core::index<0>(), [&kept](core::Atomic<int>& cell) noexcept {
        kept = core::some(core::erase_brand(core::to(cell)));
    });
    return kept.is_some() ? 0 : 1;
}
