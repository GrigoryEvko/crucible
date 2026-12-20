// Negative-compile test. This file must fail to compile.
//
// mint_syscall_latency rejects HotFgCtx.  The hot foreground context
// must never pay the multi-millisecond BPF program load and mmap.  This
// is a distinct mismatch class from the BgDrainCtx fixture: HotFgCtx
// claims the empty row, so it carries none of the three atoms the gate
// demands.

#include <crucible/perf/SyscallLatency.h>
#include <fixy/Ctx.h>

int main() { return 0; }

// Takes the set of roots as a parameter, so nothing here opens it.
[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    auto hub = crucible::perf::mint_syscall_latency(::foundation::effects::testing::foreground(),
                                                    ::fixy::InitLoadCtx{::foundation::effects::testing::init()}, roots);
    (void)hub;
    return 0;
}
