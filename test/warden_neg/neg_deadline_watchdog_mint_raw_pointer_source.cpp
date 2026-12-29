// Negative-compile test.  This file must fail to compile.
//
// The source of a watchdog is a PreemptionCounter that the watchdog owns, and a
// watchdog with no source gets a default one.  A raw pointer is no source, so a call
// with a null pointer finds no matching function.

#include <crucible/warden/DeadlineWatchdog.h>
#include <crucible/warden/Policy.h>
#include <fixy/Ctx.h>

int main() {
    crucible::warden::Policy policy = crucible::warden::Policy::production();
    auto wd = crucible::warden::mint_deadline_watchdog(::fixy::ColdInitCtx{::foundation::effects::testing::init()},
                                                       nullptr, policy);
    (void)wd;
    return 0;
}
