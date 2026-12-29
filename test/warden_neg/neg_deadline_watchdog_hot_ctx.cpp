// Negative-compile test.  This file must fail to compile.
//
// DeadlineWatchdog::observe asks for a context that owns Bg, Init or
// Test (CtxFitsDeadlineWatchdog).  The hot foreground context owns none
// of them, so the gate rejects it, and the hot path never polls the
// watchdog.  The watchdog itself comes from the mint with a valid
// startup context, so the observe call is the one reason for the
// refusal.

#include <crucible/warden/DeadlineWatchdog.h>
#include <crucible/warden/Policy.h>
#include <fixy/Ctx.h>

int main() {
    using ::crucible::warden::Policy;

    auto watchdog =
        ::crucible::warden::mint_deadline_watchdog(::fixy::ColdInitCtx{::foundation::effects::testing::init()},
                                                   ::crucible::warden::PreemptionCounter{}, Policy::production());

    ::fixy::HotFgCtx const fg = ::foundation::effects::testing::foreground();
    ::fixy::Atomic<::crucible::warden::RecordingClaim> const recorder{::crucible::warden::RecordingClaim{}};
    auto v = watchdog.observe(fg, recorder);
    (void)v;
    return 0;
}
