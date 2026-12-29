// Negative-compile test.  This file must fail to compile.
//
// The watchdog of a Vigil reads the counts of the folder of this process, which the kernel
// writes.  A different folder comes to the mint as a ThreadFolder, which only a context of a
// test makes for a planted one.  So a product cannot name a folder by its bare path.

#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

int main() { return 0; }

[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    crucible::Vigil vigil = crucible::mint_vigil_with_deadline_watchdog(
        startup, {}, roots, ::crucible::warden::Policy::production(), ::fixy::absolute_path("/srv/threads"));
    return vigil.watchdog_enabled() ? 0 : 1;
}
