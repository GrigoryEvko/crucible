// Negative-compile test. This file must fail to compile.
//
// mint_lock_contention rejects ColdInitCtx.  The load calls
// bpf(BPF_PROG_LOAD), which enters the kernel and waits while the
// verifier walks the program, so the row the gate demands carries Block.
// ColdInitCtx claims Row<Init, Alloc, IO> and no Block.  The startup
// load context claims Block on the same capability, and it is the
// context the load takes.  The second argument is a valid startup load
// context, so the gate is the one reason that the compiler rejects the
// call.

#include <crucible/perf/LockContention.h>
#include <fixy/Ctx.h>

int main() { return 0; }

// Takes the set of roots as a parameter, so nothing here opens it.
[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    auto hub = crucible::perf::mint_lock_contention(::fixy::ColdInitCtx{::foundation::effects::testing::init()},
                                                    ::fixy::InitLoadCtx{::foundation::effects::testing::init()}, roots);
    (void)hub;
    return 0;
}
