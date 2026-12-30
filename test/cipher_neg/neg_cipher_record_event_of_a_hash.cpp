// Negative compile test.  This file must fail to compile.
//
// Cipher::record_event takes a StoredObject, which only a store makes.  A
// content hash is a number that any caller can write, so a commit of it could
// name an object that the store does not hold.

#include "../cipher_root.h"
#include <fixy/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx store_ctx{eff::testing::test()};
    auto cipher = ::crucible::test::open_cipher_at(store_ctx, store_ctx.cap().alloc,
                                                   ::fixy::TextView{"/tmp/crucible_neg_record_event_of_a_hash"})
                      .expect("the fixture opens its store");
    const auto view = cipher.mint_open_view(store_ctx);
    auto committed =
        cipher.record_event(store_ctx, view, ::crucible::ContentHash{0xDEADu}, ::fixy::session::StepId{1u});
    (void)committed;
    return 0;
}
