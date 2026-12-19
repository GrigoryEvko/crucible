// Negative-compile test. This file must fail to compile.
//
// mint_steal_clock rejects HotFgCtx.  The hot foreground context must never
// pay the load of a BPF program.  This is a distinct mismatch class from the
// BgDrainCtx fixture: HotFgCtx claims the empty row, so it carries none of
// the three atoms that the gate demands.

#include <crucible/perf/StealClock.h>
#include <fixy/Ctx.h>

int main() {
    auto clock = crucible::perf::mint_steal_clock(::foundation::effects::testing::foreground(),
                                                  ::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    (void)clock;
    return 0;
}
