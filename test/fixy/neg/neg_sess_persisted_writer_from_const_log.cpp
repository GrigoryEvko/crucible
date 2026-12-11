// A const persisted log is a view of the record, and a view gives no right to
// append, so it mints no writer.

#include <fixy/Ctx.h>
#include <fixy/session/Recording.h>

namespace s = fixy::session;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    const s::PersistedSessionEventLog log{s::SessionTagId{1}};
    auto writer = s::mint_persisted_session_event_writer(ctx.cap().alloc, log);
    static_cast<void>(writer);
    return 0;
}
