// The match of a MarkedLink refuses arms that give the Ref of the linked
// object out of the match.
//
// Violation: on_link returns the Ref of the linked object in an Option.  The
// object can end after the match, as the posted object of post_and_wait ends
// with the frame of its poster, so the Ref would name an object that ended.
//
// Expected diagnostic: HoldsNoBorrow of foundation/core/Choice.h refuses the
// result of the arms, which holds an address.  Thus the call finds no match.

#include <foundation/core/Choice.h>
#include <foundation/core/MarkedLink.h>

#include <cstdint>

namespace {
struct RequestBrand {};
struct Request {
    using brand_type = RequestBrand;
    std::uint64_t question = 0;
};
using Link = ::foundation::core::MarkedLink<Request, ::foundation::core::NoMark>;
using Kept = ::foundation::core::Option<Link::LinkRef>;
}  // namespace

int main() {
    Request const request{.question = 7};
    Link const link = Link::of(request);
    Kept const kept =
        link.match([] noexcept { return Kept{::foundation::core::none}; },
                   [](Link::LinkRef linked) noexcept { return Kept{::foundation::core::some(linked)}; },
                   [](::foundation::core::NoMark /*marked*/) noexcept { return Kept{::foundation::core::none}; });
    return kept.is_some() ? 0 : 1;
}
