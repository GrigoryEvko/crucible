// The element door of an array forwards no argument that can keep a borrow of a
// local of the body.
//
// Violation: the argument is an object of the caller that holds a View.  The body
// gets an Atomic element and writes a View of its own array into the argument.
//
// Expected diagnostic: the argument twin of the door names LentArgument of
// foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
using Cell = ::foundation::core::Atomic<int>;
}  // namespace

int main() {
    ::foundation::core::FixedArray<Cell, 2> cells{};
    Holder outer{};
    cells.with_element(
        ::foundation::core::index<0>(),
        [](Cell&, Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
        },
        outer);
    return static_cast<int>(outer.note.size());
}
