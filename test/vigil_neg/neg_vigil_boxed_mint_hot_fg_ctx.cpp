// Negative-compile test.  This file must fail to compile.
//
// The hot foreground context has the empty row.  It starts no thread and
// allocates no Box, so mint_boxed_vigil refuses it, as mint_vigil does.

#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

int main() {
    ::fixy::HotFgCtx const foreground = ::foundation::effects::testing::foreground();
    return crucible::mint_boxed_vigil(foreground, {}).is_ok() ? 0 : 1;
}
