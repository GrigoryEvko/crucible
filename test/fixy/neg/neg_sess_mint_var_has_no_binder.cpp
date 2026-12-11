// Negative compile test.  This file must fail to compile.
//
// A mint admits only a well-formed protocol.  A Var with no Rec of its name
// above it names no loop, so the mint refuses the protocol.
//
// Expected diagnostic: the constraint is_well_formed_v of the mint fails.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>

namespace s = fixy::session;

namespace neg_sess_mint_var_has_no_binder_types {
struct Outer {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
}  // namespace neg_sess_mint_var_has_no_binder_types

using namespace neg_sess_mint_var_has_no_binder_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<s::Send<int, s::Var<Outer>>>(ctx, Wire{});
    static_cast<void>(handle);
    return 0;
}
