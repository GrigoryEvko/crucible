// The frame door of a Box lends no object that can keep a borrow of a local of
// the body.
//
// Violation: the object holds a View.  The body writes a View of its own array
// through a second name of the object, and the Box goes back to the caller.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    auto const back = ::foundation::core::with_mut(
        ::foundation::core::mint_box<Holder>(::foundation::effects::testing::test().alloc), [](Holder& held) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = held;
            second.note = local.view();
        });
    return static_cast<int>(back->note.size());
}
