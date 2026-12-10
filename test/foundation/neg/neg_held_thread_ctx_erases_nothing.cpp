// A held context of one thread erases nothing.
//
// Violation: the test takes a gate on a context of the brand DriverThread,
// and erases the brand of the held context.  The context of calling_thread
// that it would get holds no gate level, so the level would drop in silence.
//
// Expected diagnostic: the erase takes only a context of a thread source, so
// the call finds no function.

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
    auto const driver_bg = eff::testing::on_thread<DriverThread>(bg);
    auto const held = eff::mint_held_context<::foundation::GateLevel{1}>(driver_bg);
    auto const erased = eff::erase_thread(held);
    static_cast<void>(erased);
    return 0;
}
