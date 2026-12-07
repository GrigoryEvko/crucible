// The content-addressed marker names its payload and holds no value of
// it.  A payload that moves a token has a set change that the marker
// drops, and a delivery that a cache hit skips moves no token.  So the
// payload order does not put the marker of a token payload below the
// payload.

#include <fixy/session/ContentAddressed.h>
#include <fixy/session/Flow.h>
#include <fixy/session/Subtype.h>

namespace {

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct RegionBrand {};
using TokenPayload = ::fixy::session::Transferable<int, Region, RegionBrand>;

template <class Sub, class Super>
    requires fixy::session::is_payload_subsort_v<Sub, Super>
constexpr void accept_subsort() noexcept {}

}  // namespace

int main() {
    accept_subsort<::fixy::session::ContentAddressed<TokenPayload>, TokenPayload>();
    return 0;
}
