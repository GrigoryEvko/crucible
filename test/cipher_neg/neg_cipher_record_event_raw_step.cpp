// Negative compile test.  This file must fail to compile.
//
// Cipher::record_event takes the step of the commit as a step id.  A raw
// integer has no conversion to that id, so a count of another kind, such as
// a commit order or an op index, cannot stand for the step.

#include "../cipher_root.h"
#include <fixy/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx store_ctx{eff::testing::test()};
    auto cipher = ::crucible::test::open_cipher_at(store_ctx, store_ctx.cap().alloc,
                                                   ::fixy::TextView{"/tmp/crucible_neg_record_event_raw_step"})
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    std::uint64_t const commit_order = 1;
    const auto object = cipher.mint_test_stored_object(store_ctx, ::crucible::ContentHash{1u});
    auto committed = cipher.record_event(store_ctx, view, object, commit_order);
    (void)committed;
    return 0;
}
