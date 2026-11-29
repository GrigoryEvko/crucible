// The read frame of a Box with arguments gives each argument to the body.  A
// local closure assigns the Box of the frame a new Box, the caller gives that
// closure as an argument, and the body calls it and then reads the old object.
// The gate of the arguments of the door walks into the closure and refuses the
// call.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<int> box = fc::mint_box<int>(alloc, 1);
    auto replace = [&box, alloc]() noexcept { box = fc::mint_box<int>(alloc, 2); };
    return fc::with_view(
        box,
        [](int const& value, auto& again) noexcept {
            again();
            return value;
        },
        replace);
}
