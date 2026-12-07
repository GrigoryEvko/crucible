// The permissioned mint spends a hold whose set holds only tokens.  A hold
// that lent its region holds a loan state and no token of that region, so
// the first handle would start with a set that no token backs.  The gate
// asks that each element of the set is a token, and refuses the hold.

#include <fixy/Ctx.h>
#include <fixy/session/Flow.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace s = ::fixy::session;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

namespace open_loan_fixture {
struct Region {
    using permission_row = eff::Row<>;
};
struct Ping {};
struct Wire {};
using SendsPing = s::Send<Ping, s::End>;
}  // namespace open_loan_fixture

int main() {
    using namespace open_loan_fixture;
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto lender = s::mint_permission_hold(perm::mint_permission_root<Region>());
    auto [loan, lent] = std::move(lender).lend<Region>(1);
    auto head = s::mint_permissioned_session<SendsPing>(ctx, Wire{}, std::move(lent));
    std::move(head).detach(s::detach_reason::TestInstrumentation{});
    static_cast<void>(loan);
    return 0;
}
