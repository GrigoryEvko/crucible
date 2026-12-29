// The update door of an array gives the body no copy of an element that can keep
// a borrow of a local of the body.
//
// Violation: the element holds a View.  The body could write a View of an array of its
// own, and the door puts the copy back into the array.  The door reads only the types,
// so this body writes an empty View.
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
    array.update(::foundation::core::index<0>(),
                 [](Holder& held) noexcept { held.note = ::foundation::core::View<int const>{}; });
    return static_cast<int>(array.at(::foundation::core::index<0>()).note.size());
}
