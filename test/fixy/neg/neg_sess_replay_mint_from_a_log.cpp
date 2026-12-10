// Negative compile test.  This file must fail to compile.
//
// A replay reads a log through a cursor, which the caller builds from a log
// that outlives the replay.  The constructor of the cursor is explicit, so a
// log in the place of the cursor names no conversion, and the mint refuses it.
//
// Expected diagnostic: no conversion from the log to the cursor.
#include <fixy/Ctx.h>
#include <fixy/session/Replay.h>

namespace s = fixy::session;

int main() {
    s::SessionEventLog log;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto replayed = s::mint_replayed_session<s::Send<int, s::End>>(ctx, log, s::RoleTagId{1}, s::RoleTagId{2});
    static_cast<void>(std::move(replayed).send(1).close());
    return 0;
}
