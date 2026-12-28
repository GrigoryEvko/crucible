// A frame door of a Box moves the Box into the frame, so a body that replaces the
// object ends each older View of its storage.
//
// Violation: the program reads such a View after the frame, although the door
// gives the Box back.
//
// Expected diagnostic: the borrow check names the read and the call of the door.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

namespace {
using Items = ::foundation::core::HeapArray<int>;

[[maybe_unused]] std::size_t read_past_the_frame(::foundation::core::Box<Items> box, Items fresh) noexcept {
    ::foundation::core::View<int const> const old = box->view();
    auto const back = ::foundation::core::with_mut(std::move(box), [&fresh](Items& items) noexcept {
        items = std::move(fresh);
        return items.size();
    });
    static_cast<void>(back);
    return old.size();
}
}  // namespace

int main() { return 0; }
