// Negative compile test.  This file must fail to compile.
//
// Cipher::record_event refuses a context whose row holds Block and not
// IO.  With the IO-only fixture, this one makes each of the two atoms of
// the gate carry its own weight.

#include "../cipher_root.h"
#include <fixy/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx store_ctx{eff::testing::test()};
    auto cipher = ::crucible::test::open_cipher_at(store_ctx, store_ctx.cap().alloc,
                                                   ::fixy::TextView{"/tmp/crucible_neg_record_event_block_only"})
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    const auto block_only = store_ctx.in_row<eff::Row<eff::Effect::Block>>();
    const auto object = cipher.mint_test_stored_object(store_ctx, ::crucible::ContentHash{1u});
    cipher.record_event(block_only, view, object, ::fixy::session::StepId{1u});
    return 0;
}
