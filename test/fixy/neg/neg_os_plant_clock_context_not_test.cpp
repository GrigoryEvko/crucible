// The test door of a planted clock takes only a context that owns Test.  A
// foreground context of production code plants no clock, so no production
// caller reads a clock that a test wrote.

#include <fixy/os/ClockPlant.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

[[maybe_unused]] static void plant() {
    eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto const before = ::fixy::time::plant_clock(ctx, ::foundation::core::none);
}

int main() { return 0; }
