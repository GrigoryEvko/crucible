// Negative-compile test.  This file must fail to compile.
//
// A load that puts the schema names of a trace into the global table asks
// for the context of a Vigil's producer claim.  A context that names no
// claim is refused.  A load with no producer context leaves the names out.
// The function takes the set by reference, so nothing here builds it.

#include <crucible/TraceLoader.h>
#include <fixy/Ctx.h>

namespace {

[[maybe_unused]] void attempt(::foundation::os::RootSetRef const& roots) {
    const ::fixy::TestRunnerCtx io{::foundation::effects::testing::test()};
    auto trace = crucible::load_trace(io, ::foundation::effects::testing::foreground(), roots,
                                      ::fixy::absolute_path("/tmp/trace.crtrace"), crucible::SchemaNameReserve::none());
    (void)trace;
}

}  // namespace

int main() { return 0; }
