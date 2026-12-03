// A context that holds a gate of level 2 asks for a hold of level 1.  A held
// context admits only a level above the level that it holds, so the order of
// the two gates would invert, and the mint of the second hold does not
// compile.
//
// Expected diagnostic: mint_held_context has no candidate, because
// CtxHoldsBelow fails for the level 1.

#include <foundation/effects/Ctx.h>

namespace fe = ::foundation::effects;

namespace {
using BlockCtx = fe::ExecCtx<fe::Bg, fe::Row<fe::Effect::Bg, fe::Effect::Block>>;
}  // namespace

int main() {
    BlockCtx const load{fe::testing::bg()};
    auto const deeper = fe::mint_held_context<::foundation::GateLevel{2}>(load);
    [[maybe_unused]] auto const inverted = fe::mint_held_context<::foundation::GateLevel{1}>(deeper);
    return 0;
}
