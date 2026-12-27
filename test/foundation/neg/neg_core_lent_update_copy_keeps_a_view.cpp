// The update door of an array gives the body no copy of an element that can keep
// a borrow of a local of the body.
//
// Violation: the element holds a View.  A closure inside the body writes a View
// of the array of the body, and the door puts the copy back into the array.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::foundation::core::FixedArray<Holder, 2> array{};
    array.update(::foundation::core::index<0>(), [](Holder& held) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        [&held, &local] noexcept { held.note = local.view(); }();
    });
    return static_cast<int>(array.at(::foundation::core::index<0>()).note.size());
}
