// Negative-compile test. This file must fail to compile.
//
// mint_sense_hub rejects HotFgCtx.  The hot foreground context must
// never reach SenseHub::load(), because the BPF program load and the
// mmap path cost milliseconds.  This is a distinct mismatch class from
// the BgDrainCtx fixture: HotFgCtx claims the empty row, so it carries
// none of the three atoms the gate demands, and the foreground
// capability permits none of them either.

#include <crucible/perf/SenseHub.h>
#include <fixy/Ctx.h>

int main() { return 0; }

// Takes the set of roots as a parameter, so nothing here opens it.
[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    auto hub = crucible::perf::mint_sense_hub(::foundation::effects::testing::foreground(),
                                              ::fixy::InitLoadCtx{::foundation::effects::testing::init()}, roots);
    (void)hub;
    return 0;
}
