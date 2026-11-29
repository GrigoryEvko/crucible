// The read frame of a Box with arguments gives each argument to the body.  An
// lvalue argument stays with the caller, and the body gets a reference to it.
// The caller gives the Box of the frame itself as an argument, and the body
// assigns it a new Box and then reads the old object.  The gate of the
// arguments of the door refuses an argument that is a writer of a Box of the
// type of the frame.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<int> box = fc::mint_box<int>(alloc, 1);
    return fc::with_view(
        box,
        [alloc](int const& value, fc::Box<int>& target) noexcept {
            target = fc::mint_box<int>(alloc, 2);
            return value;
        },
        box);
}
