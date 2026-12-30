// Negative compile test.  This file must fail to compile.
//
// Cipher::record_event refuses a context whose row holds Alloc alone.  An
// allocating caller holds neither IO nor Block, and allocation is on an
// axis of its own, so it does not come near the gate.

#include "../cipher_root.h"
#include <fixy/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx store_ctx{eff::testing::test()};
    auto cipher = ::crucible::test::open_cipher_at(store_ctx, store_ctx.cap().alloc,
                                                   ::fixy::TextView{"/tmp/crucible_neg_record_event_alloc_only"})
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    const auto alloc_only = store_ctx.in_row<eff::Row<eff::Effect::Alloc>>();
    const auto object = cipher.mint_test_stored_object(store_ctx, ::crucible::ContentHash{1u});
    cipher.record_event(alloc_only, view, object, ::fixy::session::StepId{1u});
    return 0;
}
