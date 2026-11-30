// Negative-compile test.  This file must fail to compile.
//
// This unit defines Vigil::rollback, so the body below stands in a member of
// the Vigil.  A body of the compiled scope of the Vigil deactivates the context
// through the scope.  The deactivation would end the pool and the engine that
// the scope lends.  The body captures nothing, so the gate of the scope, which
// reads the captures, finds no context.  The scope gives its context only by a
// reference to const, so the call does not compile.

#include <crucible/Vigil.h>

#include <crucible/CrucibleContext.h>

namespace crucible {

bool Vigil::rollback() {
    return replay_.with_compiled([](CompiledScope& scope) noexcept { scope.context().deactivate(); }).is_some();
}

}  // namespace crucible
