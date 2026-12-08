// A body of the frame of one Box captures a second Box of the same type and
// moves it into a frame of its own.  A caller that gives the frame a Box
// which the second name also holds ends the object that the outer body
// writes.  The arm gate judges by type, so it refuses a body that reaches a
// writer of any Box of the type of the frame.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace core = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    core::Box<int> held = core::mint_box<int>(alloc, 1);
    core::Box<int> other = core::mint_box<int>(alloc, 2);
    auto [sum, back] = core::with_mut(std::move(held), [&other](int& outer) noexcept {
        auto [inner, other_back] = core::with_mut(std::move(other), [](int& value) noexcept { return value; });
        other = std::move(other_back);
        return outer + inner;
    });
    return sum + core::with_view(back, [](int const& value) noexcept { return value; });
}
