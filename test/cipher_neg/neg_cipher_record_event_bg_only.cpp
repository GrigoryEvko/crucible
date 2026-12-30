// Negative compile test.  This file must fail to compile.
//
// Cipher::record_event refuses the background drain context.  Bg names
// the background thread and does not imply IO or Block, and the drain row
// holds Bg and Alloc only.  A background thread that did not claim the two
// atoms in its row cannot record events.

#include "../cipher_root.h"
#include <fixy/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx store_ctx{eff::testing::test()};
    auto cipher = ::crucible::test::open_cipher_at(store_ctx, store_ctx.cap().alloc,
                                                   ::fixy::TextView{"/tmp/crucible_neg_record_event_bg_only"})
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    const ::fixy::BgDrainCtx drain{eff::testing::bg()};
    const auto object = cipher.mint_test_stored_object(store_ctx, ::crucible::ContentHash{1u});
    cipher.record_event(drain, view, object, ::fixy::session::StepId{1u});
    return 0;
}
