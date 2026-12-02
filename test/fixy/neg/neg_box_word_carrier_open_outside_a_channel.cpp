// Negative compile test.  This file must fail to compile.
//
// A cell of the Box carrier is trivially copyable, so a copy of a cell names
// the object of its Box a second time.  An open of a cell and an open of its
// copy would end the object two times.  So only a carrier channel opens a
// cell, with the key that only a carrier channel builds, and an open with no
// key is refused with its reason.
//
// Expected diagnostic: the deleted open of BoxWordCarrier, with its reason.

#include <fixy/Core.h>
#include <fixy/concurrent/PermissionedBoxChannel.h>

#include <utility>

namespace {

using Carrier = ::fixy::concurrent::BoxWordCarrier<int>;

int open_a_copy(Carrier::cell_type const& slot) noexcept {
    Carrier::cell_type copy = slot;
    static_cast<void>(Carrier::open(std::move(copy)));
    return 0;
}

}  // namespace

int main() {
    Carrier::cell_type const slot{};
    return open_a_copy(slot);
}
