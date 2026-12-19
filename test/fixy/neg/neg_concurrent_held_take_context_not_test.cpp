// The key of a held take comes only for a context that owns Test.  A
// foreground context of production code gets no key, so no production caller
// holds a slot of a stash in the middle of a take.

#include <fixy/concurrent/HugePageBroker.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

[[maybe_unused]] static void hold() {
    eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = ::fixy::concurrent::mint_held_take_key(ctx);
}

int main() { return 0; }
