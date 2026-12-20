// Negative compile test.  This file must fail to compile.
//
// Cipher::persist_session_events refuses the background compile context.
// Its row holds IO but not Block, and the call flushes a batch file and an
// index line to storage, which blocks.

#include "../cipher_root.h"
#include <fixy/Ctx.h>

int main() {
    const ::fixy::TestRunnerCtx store_ctx{::foundation::effects::testing::test()};
    auto cipher = ::crucible::test::open_cipher_at(store_ctx, store_ctx.cap().alloc,
                                                   ::fixy::TextView{"/tmp/crucible_neg_persist_events_compile"})
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    const ::fixy::BgCompileCtx compile{::foundation::effects::testing::bg()};
    const ::fixy::session::PersistedSessionEventLog log{::fixy::session::SessionTagId{1}};
    const auto hash = cipher.persist_session_events(compile, view, store_ctx.cap().alloc, log);
    return hash.is_ok() ? 0 : 1;
}
