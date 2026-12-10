// Negative compile test.  This file must fail to compile.
//
// A replay drives a plain handle over its cursor.  A crash-watched handle
// decides at each step whether the peer crashed, and a replay does not
// reproduce a crash, so a replayed handle refuses such an inner handle.
//
// Expected diagnostic: [Replay_Inner_Handle].
#include <fixy/Ctx.h>
#include <fixy/session/Replay.h>

#include <utility>

namespace s = fixy::session;

// These types have external linkage, because the session folds their stable
// ids.
namespace neg_sess_replay_crash_watched_inner_types {
struct Alice {};
struct Bob {};
using Proto = s::Select<s::Send<int, s::End>>;
}  // namespace neg_sess_replay_crash_watched_inner_types

using namespace neg_sess_replay_crash_watched_inner_types;

int main() {
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    s::SessionEventLog log;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto watched = s::mint_crash_session<Proto, Alice, Bob>(ctx, s::ReplayCursor{log}, cell, s::mint_crash_writer(own));
    static_cast<void>(sizeof(s::Replayed<decltype(watched)>));
    std::move(watched).detach(s::detach_reason::TestInstrumentation{});
    return 0;
}
