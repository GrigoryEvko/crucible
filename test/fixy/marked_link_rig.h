#pragma once

// The shared parts of the fixtures that make a link of an object by hand.  A link
// is a number, so no walk of the types sees that it names a local of a body.  So
// only post_and_wait makes one (foundation/core/MarkedLink.h).

#include <foundation/core/MarkedLink.h>

#include "stored_borrow_rig.h"

namespace marked_link_rig {

namespace rig = stored_borrow_rig;
namespace core = ::foundation::core;

using Link = core::MarkedLink<rig::SharedNumber, core::NoMark>;

// The number that the link names, or 0 for the empty word.
[[nodiscard]] inline int number_of(Link link) noexcept {
    return link.match([]() noexcept { return 0; },
                      [](Link::LinkRef number) noexcept { return number->value.load_acquire(); },
                      [](core::NoMark) noexcept { return 0; });
}

}  // namespace marked_link_rig
