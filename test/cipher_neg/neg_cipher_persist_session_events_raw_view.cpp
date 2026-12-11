// Negative compile test.  This file must fail to compile.
//
// Cipher::persist_session_events takes only a persisted session log, which a
// recorder that hashes by number writes.  A View of events holds hashes of
// any kind, a hash of a name too, so the store refuses it, and no hash of a
// name reaches the disk.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

int main() {
    const ::fixy::TestRunnerCtx store_ctx{::foundation::effects::testing::test()};
    auto cipher = ::crucible::Cipher::open(store_ctx, store_ctx.cap().alloc,
                                           ::fixy::mint_tagged<::fixy::tags::source::External>(
                                               ::fixy::TextView{"/tmp/crucible_neg_persist_events_raw_view"}))
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    cipher.persist_session_events(store_ctx, view, store_ctx.cap().alloc,
                                  ::fixy::View<const ::crucible::Cipher::SessionEvent>{});
    return 0;
}
