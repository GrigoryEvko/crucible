// Negative-compile test.  This file must fail to compile.
//
// The door that fixes the budget of the spin of the drain stage takes a
// context that owns Test, so no product code shortens or lengthens the spin
// of the drain.  The start context of a pipeline owns no Test.

#include <crucible/BackgroundThread.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>

namespace {

struct Scope final {};

// The handle is a parameter, so the fixture builds no ring and no log.
[[maybe_unused]] void fix_with_a_start_context(crucible::BackgroundThread::Stopped<Scope>& stopped) {
    stopped.fix_drain_budget(::fixy::InitLoadCtx{::foundation::effects::testing::init()},
                             ::foundation::os::WaitBudget::zero());
}

}  // namespace

int main() { return 0; }
