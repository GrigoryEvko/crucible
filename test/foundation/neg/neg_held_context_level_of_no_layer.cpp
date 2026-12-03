// A hold of a level whose enum is named GateLevel, in a namespace that is no
// layer.  The order of the gates reads the layer of a level from the
// namespace of its enum, so an enum of another namespace is no level, and
// the mint does not compile.
//
// Expected diagnostic: mint_held_context has no candidate, because
// IsGateLevel fails for the enum.

#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace fe = ::foundation::effects;

namespace probe_layer {
enum class GateLevel : std::uint8_t {
    first = 1,
};
}  // namespace probe_layer

namespace {
using BlockCtx = fe::ExecCtx<fe::Bg, fe::Row<fe::Effect::Bg, fe::Effect::Block>>;
}  // namespace

int main() {
    BlockCtx const load{fe::testing::bg()};
    [[maybe_unused]] auto const held = fe::mint_held_context<probe_layer::GateLevel::first>(load);
    return 0;
}
