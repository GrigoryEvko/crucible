// Negative-compile test.  This file must fail to compile.
//
// The proof of the key of a context names the Vigil as a friend, so a member of
// the Vigil builds the proof.  This unit defines Vigil::rollback for that.  A
// body of the compiled scope of the Vigil captures the context of the replay
// state by reference, mints a second key of a context, and deactivates the
// context.  The second key is a local of the body, so the gate of the scope,
// which reads the captures, finds no key.  The context is a private member of
// Vigil::ReplayState, so a member of the Vigil has no name for it that a
// deactivation takes.

#include <crucible/Vigil.h>

#include <crucible/CrucibleContext.h>
#include <foundation/core/KeyedMint.h>

namespace crucible {

bool Vigil::rollback() {
    return replay_
        .with_compiled([&context = replay_.ctx_](CompiledScope& scope) noexcept {
            static_cast<void>(scope);
            ContextKey second = ::foundation::core::mint_held_key<ContextKeyBrand>(ContextKeyBrand::key_proof{});
            context.deactivate(second);
        })
        .is_some();
}

}  // namespace crucible
