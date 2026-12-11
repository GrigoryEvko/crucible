// The second arm sends a region that the empty set of the public mint
// does not hold.  The program selects only the first arm, so no step of
// the second arm is ever compiled.  The mint walks every arm, so it
// refuses the protocol anyway.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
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
using Proto = s::Select<s::End, s::Send<perm::Permission<Region>, s::End>>;
}  // namespace

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    auto at_end = std::move(head).select<0>([](Wire&, std::size_t) noexcept { return true; });
    (void)std::move(at_end).close();
    return 0;
}
