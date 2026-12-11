// The writer of a persisted log keeps the address of the log, so a temporary
// log, which ends with the full expression, mints no writer.

#include <fixy/Ctx.h>
#include <fixy/session/Recording.h>

namespace s = fixy::session;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto writer =
        s::mint_persisted_session_event_writer(ctx.cap().alloc, s::PersistedSessionEventLog{s::SessionTagId{1}});
    static_cast<void>(writer);
    return 0;
}
