// The frame door of a OneOf lends no alternative that can keep a borrow of a
// local of the arm.
//
// Violation: one alternative holds a View, and its arm writes a View of its own
// array through the RefMut that the door gives.
//
// Expected diagnostic: the twin of the gates names LentElement of
// foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::foundation::core::OneOf<Holder, int> held{Holder{}};
    held.with_mut(
        [](auto slot) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            slot->note = local.view();
        },
        [](auto) noexcept {});
    return 0;
}
