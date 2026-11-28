// Negative-compile test.  This file must fail to compile.
//
// The proof of the key of a context names the Vigil as a friend, so a member of
// the Vigil builds the proof.  This unit defines Vigil::rollback for that.  A
// body of the compiled scope of the Vigil mints a second key of a context, and
// it deactivates the context through the scope.  The deactivation would end the
// pool and the engine that the scope lends.  The second key is a local of the
// body, so the gate of the scope, which reads the captures, finds no key.  The
// scope gives its context only for a read, so the call does not compile.

#include <crucible/Vigil.h>

#include <crucible/CrucibleContext.h>
#include <foundation/core/KeyedMint.h>

namespace crucible {

bool Vigil::rollback() {
    return replay_
        .with_compiled([](CompiledScope& scope) noexcept {
            ContextKey second = ::foundation::core::mint_held_key<ContextKeyBrand>(ContextKeyBrand::key_proof{});
            scope.context().deactivate(second);
        })
        .is_some();
}

}  // namespace crucible
