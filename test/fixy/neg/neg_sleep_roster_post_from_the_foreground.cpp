// Negative compile test.  This file must fail to compile.
//
// A post of a roster wakes parked workers with a futex call.  The foreground
// context owns no Block, so post refuses it and names the gate of the futex.
//
// Expected diagnostic: no candidate of post, with a note on CtxMayUseFutex.

#include <fixy/Core.h>
#include <fixy/concurrent/SleepRoster.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    ::fixy::concurrent::SleepRoster<1> roster{places.view(), ::foundation::os::WaitBudget::zero()};
    roster.post(::foundation::effects::testing::foreground(), ::fixy::none, ::fixy::concurrent::PostedJobs{1},
                ::fixy::concurrent::QueueBefore::empty);
    return 0;
}
