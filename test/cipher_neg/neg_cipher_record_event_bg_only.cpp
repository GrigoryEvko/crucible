// Negative compile test.  This file must fail to compile.
//
// Cipher::record_event refuses the background drain context.  Bg names
// the background thread and does not imply IO or Block, and the drain row
// holds Bg and Alloc only.  A background thread that did not claim the two
// atoms in its row cannot record events.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx store_ctx{eff::testing::test()};
    auto cipher = ::crucible::Cipher::open(store_ctx, store_ctx.cap().alloc,
                                           ::fixy::mint_tagged<::fixy::tags::source::External>(
                                               ::fixy::TextView{"/tmp/crucible_neg_record_event_bg_only"}))
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    const ::fixy::BgDrainCtx drain{eff::testing::bg()};
    cipher.record_event(drain, view, ::crucible::ContentHash{1u}, ::fixy::session::StepId{1u});
    return 0;
}
