// Negative compile test.  This file must fail to compile.
//
// The mint of a replay opens its session under a context, as each session
// mint does.  A value that is no context fails the gate of the mint.
//
// Expected diagnostic: the constraint CtxFitsSession of the mint is not
// satisfied.
#include <fixy/session/Replay.h>

namespace s = fixy::session;

int main() {
    s::SessionEventLog log;
    const int not_a_context = 0;
    auto replayed = s::mint_replayed_session<s::Send<int, s::End>>(not_a_context, s::ReplayCursor{log}, s::RoleTagId{1},
                                                                   s::RoleTagId{2});
    static_cast<void>(std::move(replayed).send(1).close());
    return 0;
}
