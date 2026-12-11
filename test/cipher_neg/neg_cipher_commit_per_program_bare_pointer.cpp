// Negative compile test.  This file must fail to compile.
//
// Cipher::commit_per_program refuses a bare region pointer.  The warm tier
// outlives one request, so the gate demands a band that states a scope of
// PER_PROGRAM or wider, and a bare pointer states none.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>
#include <foundation/Quarantine.h>

int main() {
    const ::fixy::TestRunnerCtx store_ctx{::foundation::effects::testing::test()};
    auto cipher = ::crucible::Cipher::open(store_ctx, store_ctx.cap().alloc,
                                           ::fixy::mint_tagged<::fixy::tags::source::External>(
                                               ::fixy::TextView{"/tmp/crucible_neg_program_bare_pointer"}))
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);

    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[raw-pointer-typed]: the fixture gives a raw pointer to a typed door, and the door refuses it")
    const ::crucible::RegionNode* bare = nullptr;
    auto result = cipher.commit_per_program(store_ctx, view, bare);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return static_cast<int>(static_cast<bool>(std::move(result).consume()));
}
