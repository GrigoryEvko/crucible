// Negative compile test.  This file must fail to compile.
//
// Cipher::hash_at_step takes the step of the read as a step id.  A raw
// integer has no conversion to that id, so a count of another kind cannot
// stand for the step.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx store_ctx{eff::testing::test()};
    auto cipher = ::crucible::Cipher::open(store_ctx, store_ctx.cap().alloc,
                                           ::fixy::mint_tagged<::fixy::tags::source::External>(
                                               ::fixy::TextView{"/tmp/crucible_neg_hash_at_step_raw_step"}))
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    std::uint64_t const region_count = 1;
    auto hash = cipher.hash_at_step(view, region_count);
    (void)hash;
    return 0;
}
