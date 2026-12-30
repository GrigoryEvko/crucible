// Negative compile test.  This file must fail to compile.
//
// Cipher::mint_test_stored_object takes a context whose row holds Test.  A
// test context that a caller narrowed to the row of the store keeps the test
// source, but its row claims no Test, so the mint refuses it.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

// Only Cipher::open builds a store, so the probe takes one.
[[maybe_unused]] static void probe(crucible::Cipher const& cipher) {
    const ::fixy::TestRunnerCtx store_ctx{::foundation::effects::testing::test()};
    const auto narrowed = store_ctx.in_row<crucible::Cipher::record_event_required_row>();
    (void)cipher.mint_test_stored_object(narrowed, ::crucible::ContentHash{1u});
}

int main() { return 0; }
