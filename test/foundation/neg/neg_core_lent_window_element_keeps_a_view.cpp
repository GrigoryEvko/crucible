// The window door of a stack lends no element that can keep a borrow of a local
// of the arm.
//
// Violation: the element holds a View.  The arm could write a View of its own array
// into an element of the window, and the stack keeps the element for a later
// window.  The door reads only the types, so this arm writes an empty View.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <foundation/core/Region.h>
#include <foundation/core/WindowStack.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::foundation::core::WindowStack<Holder, 2> stack{};
    stack.with_window(
        ::foundation::core::WindowCount{1},
        [](auto window) noexcept {
            for (Holder& held : window)
                held.note = ::foundation::core::View<int const>{};
        },
        [] noexcept {});
    return 0;
}
