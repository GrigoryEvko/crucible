// Negative compile test.  This file must fail to compile.
//
// Cipher::mint_open_view refuses the cold startup context.  Its row admits
// IO but not Block, and a write through an open view flushes object files
// to storage, which blocks.  A context must admit both effects.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

// Only Cipher::open builds a store, so the probe takes one.
[[maybe_unused]] static void probe(::crucible::Cipher const& cipher) {
    auto view = cipher.mint_open_view(::fixy::ColdInitCtx{::foundation::effects::testing::init()});
    (void)view;
}

int main() { return 0; }
