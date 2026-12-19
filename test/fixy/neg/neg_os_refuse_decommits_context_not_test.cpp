// The test door of a refused decommit takes only a context that owns Test.
// A foreground context of production code refuses no decommit, so no
// production caller keeps frames that a decommit would give back.

#include <fixy/os/DecommitRefusal.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

[[maybe_unused]] static void refuse(::foundation::os::Reservation& reservation) {
    eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    ::fixy::pages::refuse_decommits(ctx, reservation);
}

int main() { return 0; }
