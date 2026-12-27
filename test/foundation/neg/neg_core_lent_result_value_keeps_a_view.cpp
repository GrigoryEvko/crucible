// The frame door of a Result lends no value that can keep a borrow of a local of
// the arm.
//
// Violation: the value holds a View, and the arm writes a View of its own array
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
enum class Refusal : unsigned char {
    none,
    some
};
}  // namespace

int main() {
    ::foundation::core::Result<Holder, Refusal> held{Holder{}};
    held.with_mut(
        [](auto slot) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            slot->note = local.view();
        },
        [](auto) noexcept {});
    return held.is_ok() ? 0 : 1;
}
