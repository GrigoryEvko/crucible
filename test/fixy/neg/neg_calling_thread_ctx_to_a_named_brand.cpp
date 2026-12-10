// No route goes from a context of calling_thread back to a named brand.
//
// Violation: the test takes the bare background source of a context of
// calling_thread, and builds from it the context of the brand DriverThread.
// The context would then name a thread that no door tested.
//
// Expected diagnostic: the thread source has no public constructor from the
// bare source, so the build of the named context finds no constructor.

#include <fixy/Ctx.h>

namespace eff = foundation::effects;

namespace {
struct DriverThread final {};
}  // namespace

int main() {
    fixy::BgLoadCtx const bg{eff::testing::bg()};
    eff::child_context_t<fixy::BgLoadCtx, DriverThread> const named{bg.cap()};
    static_cast<void>(named);
    return 0;
}
