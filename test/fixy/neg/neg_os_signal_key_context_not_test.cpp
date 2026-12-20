// The test door of the signal door takes only a context that owns Test.  A
// foreground context of production code gets no key, so no production caller
// changes an action, a mask or an alternate stack through the door.

#include <fixy/os/SignalTesting.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

[[maybe_unused]] static void take_key() {
    eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = ::fixy::signal::mint_test_signal_key(ctx);
}

int main() { return 0; }
