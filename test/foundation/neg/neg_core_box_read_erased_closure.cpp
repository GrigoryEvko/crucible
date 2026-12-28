// The body of the read frame of a Box holds a const reference to the object.
// A CallRef hides a closure that assigns the Box a new Box, and the body calls
// the CallRef and then reads the old object.  The walk of the writers reads
// nothing behind the erased address of the CallRef.  So the store gate of the
// door refuses the body, because a CallRef hides the captures of its callable.

#include <foundation/core/CallRef.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<int> box = fc::mint_box<int>(alloc, 1);
    auto replace = [&box, alloc]() noexcept { box = fc::mint_box<int>(alloc, 2); };
    fc::CallRef<void() noexcept> const hidden{replace};
    return fc::with_view(box, [&hidden](int const& value) noexcept {
        hidden();
        return value;
    });
}
