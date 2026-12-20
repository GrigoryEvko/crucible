// Negative-compile test. This file must fail to compile.
//
// Senses::load_all takes the startup load context.  A background load
// context also claims Block, but its capability source is the background
// source.  No conversion makes it a startup load context, so the compiler
// rejects the call.  The set of roots comes from the caller, so the context
// is the one argument that the load refuses.

#include <crucible/perf/Senses.h>
#include <fixy/Ctx.h>

int main() { return 0; }

[[maybe_unused]] static int attempt(::foundation::os::RootSetRef const& roots) {
    const ::fixy::BgLoadCtx background{::foundation::effects::testing::bg()};
    auto s = crucible::perf::Senses::load_all(background, roots);
    (void)s;
    return 0;
}
