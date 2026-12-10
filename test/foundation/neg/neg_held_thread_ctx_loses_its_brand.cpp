// A held context of one thread keeps the brand of the thread.
//
// Violation: the test takes a gate on a context of the brand DriverThread, and
// then builds a context of the bare background source from the held source.
// That context would name no thread, and it could go to another thread.
//
// Expected diagnostic: the held source is no background source and has no
// conversion to one, so the build of the bare context finds no constructor.

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

namespace {
using BgCtx = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block,
                                             eff::Effect::Nondet, eff::Effect::Div>>;

// The brand of the thread of the context of the fixture.
struct DriverThread {};
}  // namespace

int main() {
    BgCtx const bg{eff::testing::bg()};
    auto const main_bg = eff::testing::on_thread<DriverThread>(bg);
    auto const held = eff::mint_held_context<::foundation::GateLevel{1}>(main_bg);
    BgCtx const stripped(held.cap());
    static_cast<void>(stripped);
    return 0;
}
