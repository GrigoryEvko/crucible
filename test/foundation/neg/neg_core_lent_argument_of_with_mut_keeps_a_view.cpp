// The frame door of a Box forwards no argument that can keep a borrow of a local
// of the body.
//
// Violation: the argument is an object of the caller that holds a View.  The body
// writes a View of its own array through a second name of the argument, and the
// caller keeps the object after the call.
//
// Expected diagnostic: the argument twin of the door names LentArgument of
// foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    auto box = ::foundation::core::mint_box<int>(::foundation::effects::testing::test().alloc, 3);
    Holder outer{};
    auto const back = ::foundation::core::with_mut(
        std::move(box),
        [](int&, Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
        },
        outer);
    return *back + static_cast<int>(outer.note.size());
}
