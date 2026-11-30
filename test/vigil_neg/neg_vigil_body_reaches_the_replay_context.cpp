// Negative-compile test.  This file must fail to compile.
//
// This unit defines Vigil::rollback, so the body below stands in a member of
// the Vigil.  A body of the compiled scope of the Vigil captures the context of
// the replay state by reference and deactivates it.  The context is a private
// member of Vigil::ReplayState, so a member of the Vigil has no name for it
// that a deactivation takes.

#include <crucible/Vigil.h>

#include <crucible/CrucibleContext.h>

namespace crucible {

bool Vigil::rollback() {
    return replay_
        .with_compiled([&context = replay_.ctx_](CompiledScope& scope) noexcept {
            static_cast<void>(scope);
            context.deactivate();
        })
        .is_some();
}

}  // namespace crucible
