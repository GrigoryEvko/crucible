// The permissioned mint starts a session with the set of the tokens of the
// hold that it spends.  A hold of no token has the empty set, and
// mint_session is the mint for that case.  The gate refuses an empty set,
// so one session has one mint for each shape of its start.

#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Ctx.h>

#include <utility>

namespace s = ::fixy::session;
namespace eff = ::foundation::effects;

namespace no_tokens_fixture {
struct Ping {};
struct Wire {};
using SendsPing = s::Send<Ping, s::End>;
}  // namespace no_tokens_fixture

int main() {
    using namespace no_tokens_fixture;
    const eff::detail::ctx_witnesses::BgWitness ctx{eff::testing::bg()};
    auto head = s::mint_permissioned_session<SendsPing>(ctx, Wire{}, s::mint_permission_hold());
    std::move(head).detach(s::detach_reason::TestInstrumentation{});
    return 0;
}
