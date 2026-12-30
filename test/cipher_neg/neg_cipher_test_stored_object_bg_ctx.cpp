// Negative compile test.  This file must fail to compile.
//
// Cipher::mint_test_stored_object makes an object that no store wrote, for a
// test.  A background context, which each product writer of the store holds,
// owns no Test, so the mint refuses it.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

// Only Cipher::open builds a store, so the probe takes one.
[[maybe_unused]] static void probe(crucible::Cipher const& cipher, ::fixy::BgLoadCtx const& background) {
    (void)cipher.mint_test_stored_object(background, ::crucible::ContentHash{1u});
}

int main() { return 0; }
