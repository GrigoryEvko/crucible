// Negative compile test.  This file must fail to compile.
//
// A replay checks a send by the digest of the image of its payload.  A class
// with no byte image of foundation/core/Protocol.h has no digest in the log,
// so the replay refuses its send.
//
// Expected diagnostic: [Replay_Payload_Has_No_Image].
#include <fixy/Ctx.h>
#include <fixy/session/Replay.h>

namespace s = fixy::session;

// The payload has external linkage, because the session folds its stable id.
namespace neg_sess_replay_payload_has_no_image_types {
struct Plain {
    int value = 0;
};
}  // namespace neg_sess_replay_payload_has_no_image_types

using neg_sess_replay_payload_has_no_image_types::Plain;

int main() {
    s::SessionEventLog log;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto replayed =
        s::mint_replayed_session<s::Send<Plain, s::End>>(ctx, s::ReplayCursor{log}, s::RoleTagId{1}, s::RoleTagId{2});
    static_cast<void>(std::move(replayed).send(Plain{}).close());
    return 0;
}
