// Negative-compile test.  This file must fail to compile.
//
// A load that puts the schema names of a trace into the global table asks
// for the foreground context of a Vigil's producer claim.  The context of
// another state's claim proves that its holder owns that state, not a Vigil.
// The function takes the set by reference, so nothing here builds it.

#include <crucible/TraceLoader.h>
#include <fixy/Ctx.h>

namespace {

struct Stranger {};

[[maybe_unused]] void attempt(::foundation::os::RootSetRef const& roots) {
    const ::fixy::TestRunnerCtx io{::foundation::effects::testing::test()};
    auto trace = crucible::load_trace(io, ::foundation::effects::testing::foreground<Stranger>(), roots,
                                      ::fixy::absolute_path("/tmp/trace.crtrace"), crucible::SchemaNameReserve::none());
    (void)trace;
}

}  // namespace

int main() { return 0; }
