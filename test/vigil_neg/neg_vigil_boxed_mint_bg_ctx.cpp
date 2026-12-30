// Negative-compile test.  This file must fail to compile.
//
// A background context runs a stage of the pipeline of a Vigil that exists.
// It owns no Init atom, so mint_boxed_vigil refuses it, as mint_vigil does.

#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

int main() {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    return crucible::mint_boxed_vigil(bg, {}).is_ok() ? 0 : 1;
}
