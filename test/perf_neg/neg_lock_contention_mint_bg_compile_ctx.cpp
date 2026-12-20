// Negative-compile test. This file must fail to compile.
//
// mint_lock_contention rejects BgCompileCtx.  That context holds the
// background capability and claims Row<Bg, Alloc, IO>, so it satisfies
// two of the three atoms the gate demands and fails on Block alone.
//
// This is a distinct mismatch class from the ColdInitCtx fixture: the
// capability source is a different one, and the row is short by the
// same atom.  The pair proves the gate reads the wait rather than the
// capability source.  The background load context claims Block on top
// of this row, and the gate admits it.

#include <crucible/perf/LockContention.h>
#include <fixy/Ctx.h>

int main() { return 0; }

// Takes the set of roots as a parameter, so nothing here opens it.
[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    auto hub = crucible::perf::mint_lock_contention(::fixy::BgCompileCtx{::foundation::effects::testing::bg()},
                                                    ::fixy::InitLoadCtx{::foundation::effects::testing::init()}, roots);
    (void)hub;
    return 0;
}
