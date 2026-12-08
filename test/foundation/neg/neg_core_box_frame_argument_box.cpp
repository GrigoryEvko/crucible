// The frame of a Box with arguments gives each argument to the body.  The
// caller gives a second Box of the type of the frame as an argument, and the
// body assigns it a new Box.  The gate of the arguments of the door judges by
// type, as the arm gate does, so it refuses an argument that is a writer of a
// Box of the type of the frame.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<int> box = fc::mint_box<int>(alloc, 1);
    fc::Box<int> other = fc::mint_box<int>(alloc, 3);
    auto [value, back] = fc::with_mut(
        std::move(box),
        [alloc](int& object, fc::Box<int>& target) noexcept {
            target = fc::mint_box<int>(alloc, 2);
            return object;
        },
        other);
    return value + fc::with_view(back, [](int const& object) noexcept { return object; });
}
