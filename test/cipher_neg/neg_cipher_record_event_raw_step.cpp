// Negative compile test.  This file must fail to compile.
//
// Cipher::record_event takes the step of the commit as a step id.  A raw
// integer has no conversion to that id, so a count of another kind, such as
// a commit order or an op index, cannot stand for the step.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx store_ctx{eff::testing::test()};
    auto cipher = ::crucible::Cipher::open(store_ctx, store_ctx.cap().alloc,
                                           ::fixy::mint_tagged<::fixy::tags::source::External>(
                                               ::fixy::TextView{"/tmp/crucible_neg_record_event_raw_step"}))
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    std::uint64_t const commit_order = 1;
    auto committed = cipher.record_event(store_ctx, view, ::crucible::ContentHash{1u}, commit_order);
    (void)committed;
    return 0;
}
