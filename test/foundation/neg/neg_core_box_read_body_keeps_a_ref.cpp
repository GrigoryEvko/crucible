// The body of the read frame of a Box keeps a Ref of the object in a variable
// that it captures by reference.  The Ref outlives the frame, so a later move
// or end of the Box ends the object that the Ref names.  The store twin of the
// door (StoringBody of foundation/core/DoorGates.h) refuses the body with its
// reason.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

int main() {
    fc::Box<int> const box = fc::mint_box<int>(::foundation::effects::testing::test().alloc, 41);
    fc::Option<fc::Ref<int const>> kept{fc::none};
    fc::with_view(box, [&kept](int const& object) noexcept { kept = fc::some(fc::erase_brand(fc::to(object))); });
    return kept.is_some() ? 0 : 1;
}
