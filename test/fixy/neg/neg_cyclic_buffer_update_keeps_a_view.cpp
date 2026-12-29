// The update door of a ring gives the body no copy of an element that can keep a
// borrow of a local of the body.
//
// Violation: the element holds a View, and the door puts the copy into the ring.
// The body could leave a View of its own array in the copy.  The door reads only
// the types, so this body writes nothing.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <fixy/CyclicBuffer.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::fixy::CyclicBuffer<Holder, 2> ring{};
    ring.push(Holder{});
    ring.update(ring.slot_back(::foundation::core::index<0>()), [](Holder&) noexcept {});
    return 0;
}
