// Negative-compile test. This file must fail to compile.
//
// mint_steal_clock rejects BgDrainCtx.  That context claims Row<Bg, Alloc>
// and carries neither IO nor Block, and the gate demands all three of Alloc,
// IO and Block.  The load of the steal clock calls bpf(BPF_PROG_LOAD), which
// waits on the kernel verifier.  The second argument is a valid startup load
// context, so the gate is the one reason that the compiler rejects the call.

#include <crucible/perf/StealClock.h>
#include <fixy/Ctx.h>

int main() {
    auto clock = crucible::perf::mint_steal_clock(::fixy::BgDrainCtx{::foundation::effects::testing::bg()},
                                                  ::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    (void)clock;
    return 0;
}
