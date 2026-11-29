// The body of the read frame of a Box holds a const reference to the object.
// A local closure captures the Box and assigns it a new Box, and the body
// calls that closure and then reads the old object.  The rule borrow-match
// does not read the captures of a closure that the body captures.  The gate of
// the captures of the door walks into that closure and refuses the call.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<int> box = fc::mint_box<int>(alloc, 1);
    auto replace = [&box, alloc]() noexcept { box = fc::mint_box<int>(alloc, 2); };
    return fc::with_view(box, [&replace](int const& value) noexcept {
        replace();
        return value;
    });
}
