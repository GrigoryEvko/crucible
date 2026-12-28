// Negative-compile test.  This file must fail to compile.
//
// A Senses owns its facades, and its end unmaps their memory.  A Ref of the hub of
// a temporary Senses would name unmapped memory after the full expression.  The
// getter takes only a named Senses.

#include <crucible/perf/Senses.h>

[[maybe_unused]] static bool has_hub(::fixy::InitLoadCtx const& ctx, ::foundation::os::RootSetRef const& roots) {
    auto const hub = crucible::perf::Senses::load_all(ctx, roots).sense_hub();
    return hub.is_some();
}

int main() { return 0; }
