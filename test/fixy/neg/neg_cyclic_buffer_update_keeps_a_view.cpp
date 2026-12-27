// The update door of a ring gives the body no copy of an element that can keep a
// borrow of a local of the body.
//
// Violation: the element holds a View.  The body writes a View of its own array
// through a second name of the copy, and the door puts the copy into the ring.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <fixy/CyclicBuffer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::fixy::CyclicBuffer<Holder, 2> ring{};
    ring.push(Holder{});
    ring.update(ring.slot_back(::foundation::core::index<0>()), [](Holder& held) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        Holder& second = held;
        second.note = local.view();
    });
    return 0;
}
