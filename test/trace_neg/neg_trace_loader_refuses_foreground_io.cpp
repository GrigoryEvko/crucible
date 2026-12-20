// Negative-compile test.  This file must fail to compile.
//
// A load reads a file, so it asks for a context that owns IO and Block.
// The foreground context of a Vigil's producer claim owns neither, so the
// foreground thread cannot load a trace.  The function takes the set by
// reference, so nothing here builds it.

#include <crucible/TraceLoader.h>

namespace {

[[maybe_unused]] void attempt(::foundation::os::RootSetRef const& roots) {
    auto trace = crucible::load_trace(::foundation::effects::testing::foreground<crucible::Vigil>(), roots,
                                      ::fixy::absolute_path("/tmp/trace.crtrace"));
    (void)trace;
}

}  // namespace

int main() { return 0; }
