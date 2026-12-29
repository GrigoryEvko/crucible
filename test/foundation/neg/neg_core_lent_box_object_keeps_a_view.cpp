// The frame door of a Box lends no object that can keep a borrow of a local of
// the body.
//
// Violation: the object holds a View, and the Box goes back to the caller.  The
// body could leave a View of its own array there.  The door reads only the types,
// so this body writes nothing.
//
// Expected diagnostic: the store twin of the door gives the reason.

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
        ::foundation::core::mint_box<Holder>(::foundation::effects::testing::test().alloc), [](Holder&) noexcept {});
    return static_cast<int>(back->note.size());
}
