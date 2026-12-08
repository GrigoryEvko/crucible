// The frame of a Box with arguments gives each argument to the body.  A local
// closure assigns a Box of the type of the frame a new Box, the caller gives
// that closure as an argument, and the body calls it.  The gate of the
// arguments of the door walks into the closure and refuses the call.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<int> box = fc::mint_box<int>(alloc, 1);
    fc::Box<int> other = fc::mint_box<int>(alloc, 3);
    auto replace = [&other, alloc]() noexcept { other = fc::mint_box<int>(alloc, 2); };
    auto [value, back] = fc::with_mut(
        std::move(box),
        [](int& object, auto& again) noexcept {
            again();
            return object;
        },
        replace);
    return value + fc::with_view(back, [](int const& object) noexcept { return object; });
}
