// A message that carries a Permission moves its region to the peer, so
// the sender must hold that region in its permission set.  The public mint
// starts with an empty set, so it refuses this protocol before any send.
// fixy/session/Flow.h computes what the payload takes, and the mint
// walks the whole protocol with it.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
using Proto = s::Send<perm::Permission<Region>, s::End>;
}  // namespace

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    auto at_end =
        std::move(head).send(perm::mint_permission_root<Region>(), [](Wire&, perm::Permission<Region>& token) noexcept {
            ::foundation::linear::drop(std::move(token));
            return true;
        });
    (void)std::move(at_end).close();
    return 0;
}
