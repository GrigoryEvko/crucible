// Negative-compile test. This file must fail to compile.
//
// mint_sense_hub rejects BgDrainCtx.  That context claims
// Row<Bg, Alloc> and carries neither IO nor Block, and the gate demands
// all three of Alloc, IO and Block.  SenseHub::load() loads a BPF
// program and attaches a tracepoint through bpf() and
// perf_event_open(), and maps the counter array.  The
// bpf(BPF_PROG_LOAD) call waits on the kernel verifier.

#include <crucible/perf/SenseHub.h>
#include <fixy/Ctx.h>

int main() { return 0; }

// Takes the set of roots as a parameter, so nothing here opens it.
[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    auto hub = crucible::perf::mint_sense_hub(::fixy::BgDrainCtx{::foundation::effects::testing::bg()},
                                              ::fixy::InitLoadCtx{::foundation::effects::testing::init()}, roots);
    (void)hub;
    return 0;
}
