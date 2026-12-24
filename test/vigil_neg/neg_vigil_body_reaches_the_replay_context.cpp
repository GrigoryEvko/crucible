// Negative-compile test.  This file must fail to compile.
//
// This unit defines Vigil::rollback, so the body below stands in a member of
// the Vigil.  A body of the compiled scope of the Vigil captures the context of
// the replay state by reference and deactivates it.  The context is a private
// member of Vigil::ReplayState, so a member of the Vigil has no name for it
// that a deactivation takes.  The compiler refuses the capture, so the unit does
// not give the body to with_compiled.

#include <crucible/Vigil.h>

#include <crucible/CrucibleContext.h>

namespace crucible {

bool Vigil::rollback() {
    auto body = [&context = replay_.ctx_](CompiledScope& scope) noexcept {
        static_cast<void>(scope);
        context.deactivate();
    };
    static_cast<void>(body);
    return false;
}

}  // namespace crucible
