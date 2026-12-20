// Negative-compile test. This file must fail to compile.
//
// load_sched_switch takes the startup load context.  A background load
// context also claims Block, but its capability source is the background
// source.  No conversion makes it a startup load context, so the compiler
// rejects the call.  The set of roots comes from the caller, so the context
// is the one argument that the load refuses.

#include <crucible/perf/SchedSwitch.h>
#include <fixy/Ctx.h>

int main() { return 0; }

[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    const ::fixy::BgLoadCtx background{::foundation::effects::testing::bg()};
    ::fixy::Option<crucible::perf::SchedSwitch> hub = crucible::perf::load_sched_switch(background, roots);
    (void)hub;
    return 0;
}
