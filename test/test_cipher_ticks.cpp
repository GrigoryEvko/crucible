// The body of cipher_session_log::record_test_ticks, in a unit of its own, so
// the recorder of the session does not grow the unit of test_cipher.cpp.

#include "cipher_session_log.h"

#include <fixy/Ctx.h>

void cipher_session_log::record_test_ticks(s::PersistedSessionEventLog& log) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    record_ticks(ctx, ctx.cap().alloc, log, 40);
}
