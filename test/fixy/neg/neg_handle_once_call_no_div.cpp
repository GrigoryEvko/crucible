// Negative compile test.  This file must fail to compile.
//
// A thread that loses the race of Once::call waits until the winner ends, and
// a long wait sleeps.  The wait has no bound, so the call asks for a context
// that owns Div and Alloc.  The foreground context of the hot path owns no
// atom, so it fails the gate.
//
// Expected diagnostic: CtxMayDoze is not satisfied for the foreground context.

#include <fixy/Ctx.h>
#include <fixy/handle/Once.h>
#include <foundation/effects/Ctx.h>

namespace h = fixy::handle;

int main() {
    const ::fixy::HotFgCtx fg = ::foundation::effects::testing::foreground();
    h::Once once{};
    once.call(fg, []() noexcept {});
    return 0;
}
