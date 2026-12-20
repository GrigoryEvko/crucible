// Negative-compile test. This file must fail to compile.
//
// load_lock_contention takes the startup load context.  A background load
// context also claims Block, but its capability source is the background
// source.  No conversion makes it a startup load context, so the compiler
// rejects the call.  The set of roots comes from the caller, so the context
// is the one argument that the load refuses.

#include <crucible/perf/LockContention.h>
#include <fixy/Ctx.h>

int main() { return 0; }

[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    const ::fixy::BgLoadCtx background{::foundation::effects::testing::bg()};
    ::fixy::Option<crucible::perf::LockContention> hub = crucible::perf::load_lock_contention(background, roots);
    (void)hub;
    return 0;
}
