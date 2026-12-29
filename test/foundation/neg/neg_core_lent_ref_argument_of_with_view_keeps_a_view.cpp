// A Ref that a caller passes by value names an object of the caller, so the read
// frame of a Box asks it as a capture by value.
//
// Violation: the argument is a Ref of an object that holds a View.  The body could
// write a View of its own array through the Ref, and the caller keeps the object.  The
// door reads only the types, so this body writes an empty View.
//
// Expected diagnostic: the argument twin of the door names LentArgument of
// foundation/core/CaptureStore.h.

#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    auto const box = ::foundation::core::mint_box<int>(::foundation::effects::testing::test().alloc, 3);
    Holder outer{};
    ::foundation::core::with_view(
        box, [](int const&, auto other) noexcept { other->note = ::foundation::core::View<int const>{}; },
        ::foundation::core::to(outer));
    return static_cast<int>(outer.note.size());
}
