// Negative-compile test.  This file must fail to compile.
//
// DeadlineWatchdog::observe is constrained on IsCtx.  A bare int is
// not an execution context, so the constrained template parameter
// rejects it before the row check (CtxFitsDeadlineWatchdog) runs.  The
// watchdog itself comes from the mint with a valid startup context, so
// the observe call is the one reason for the refusal.

#include <crucible/warden/DeadlineWatchdog.h>
#include <crucible/warden/Policy.h>
#include <fixy/Ctx.h>

int main() {
    using ::crucible::warden::Policy;

    auto watchdog =
        ::crucible::warden::mint_deadline_watchdog(::fixy::ColdInitCtx{::foundation::effects::testing::init()},
                                                   ::crucible::warden::PreemptionCounter{}, Policy::production());

    ::fixy::Atomic<::crucible::warden::RecordingClaim> const recorder{::crucible::warden::RecordingClaim{}};
    auto v = watchdog.observe(7, recorder);
    (void)v;
    return 0;
}
