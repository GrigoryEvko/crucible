// A log that the Cipher gives back holds the events of a session and no image
// of a payload, because the Cipher stores no image.  So a replay over it has
// no value to give for a receive, and the receive does not compile, in place
// of a pass with no check.

#include <fixy/Ctx.h>
#include <fixy/session/Replay.h>

namespace s = fixy::session;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    s::RestoredSessionEventLog restored{ctx.cap().alloc, s::SessionTagId{1}};
    auto replayed = s::mint_replayed_session<s::Recv<int, s::End>>(ctx, s::ReplayCursor{restored}, s::RoleTagId{1},
                                                                   s::RoleTagId{2});
    auto [value, at_end] = std::move(replayed).recv();
    static_cast<void>(value);
    static_cast<void>(std::move(at_end).close());
    return 0;
}
