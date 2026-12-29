// Negative-compile test.  This file must fail to compile.
//
// The wire holds a descriptor and a token.  Its class states that it owes a consume, and it carries no
// annotation linear.  The token states its own end, but that says nothing about the descriptor, which a
// detach of the session would lose.
//
// Expected diagnostic: the deleted detach of a session whose Resource owes a consume.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
template <class Token>
struct [[nodiscard]][[= ::foundation::linear::owes_consume{}]] SocketWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    Token token;
    int descriptor = 0;
    [[nodiscard]] int close() && noexcept {
        ::foundation::linear::drop(std::move(token));
        return descriptor;
    }
};
}  // namespace

int main() {
    namespace s = ::fixy::session;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto session = s::mint_session<s::Send<int, s::End>>(
        ctx, SocketWire{::foundation::permissions::mint_permission_root<Region>(), 3});
    std::move(session).detach(s::detach_reason::TestInstrumentation{});
    return 0;
}
