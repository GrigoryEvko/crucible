// Negative compile test.  This file must fail to compile.
//
// A body of with_mut writes the link of its own local into a link of its caller, and
// the caller reads the link after the frame of the body ended.  Only post_and_wait
// makes a link of an object, so the maker is private.

#include <fixy/Core.h>

#include "../marked_link_rig.h"

namespace links = marked_link_rig;
namespace rig = stored_borrow_rig;

int main() {
    links::Link link{};
    static_cast<void>(rig::core::with_mut(rig::make_items(), [&link](auto) noexcept {
        rig::SharedNumber const local{};
        link = links::Link::of_(local);
    }));
    return links::number_of(link);
}
