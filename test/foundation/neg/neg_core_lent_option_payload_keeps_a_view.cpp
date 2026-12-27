// The frame door of an Option lends no payload that can keep a borrow of a local
// of the arm.
//
// Violation: the payload holds a View, and the arm writes a View of its own array
// through the RefMut that the door gives.
//
// Expected diagnostic: the twin of the gates names LentElement of
// foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    auto held = ::foundation::core::Option<Holder>::some(Holder{});
    held.with_mut(
        [](auto slot) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            slot->note = local.view();
        },
        [] noexcept {});
    return held.is_some() ? 0 : 1;
}
