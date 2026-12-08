// Negative compile test.  This file must fail to compile.
//
// Cipher::mint_open_view refuses the hot foreground context.  Every write
// through an open view writes object files and flushes them, so the view
// needs a context whose row admits IO and Block, and the hot foreground
// row is empty.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

// Only Cipher::open builds a store, so the probe takes one.
[[maybe_unused]] static void probe(::crucible::Cipher const& cipher) {
    auto view = cipher.mint_open_view(::foundation::effects::testing::foreground());
    (void)view;
}

int main() { return 0; }
