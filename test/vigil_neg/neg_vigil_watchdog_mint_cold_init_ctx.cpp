// Negative-compile test.  This file must fail to compile.
//
// The start of a Vigil seals the schema table and the kernel table, which
// spins, and the watchdog opens the folder of the threads, which can wait in the
// kernel.  The cold init context admits neither, so mint_vigil_with_deadline_watchdog
// refuses it, and the startup load context is the one context of a Vigil.
// The set of roots comes from the caller, so the context is the one argument
// that the mint refuses.

#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

int main() { return 0; }

[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    ::fixy::ColdInitCtx const startup{::foundation::effects::testing::init()};
    crucible::Vigil vigil =
        crucible::mint_vigil_with_deadline_watchdog(startup, {}, roots, ::crucible::warden::Policy::production());
    return vigil.watchdog_enabled() ? 0 : 1;
}
