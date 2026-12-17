// Negative compile test.  This file must fail to compile.
//
// A post of a roster wakes a parked worker with a futex call when no worker
// searches.  The foreground context owns no Block, so post refuses it and
// names the gate of the futex.
//
// Expected diagnostic: no candidate of post, with a note on CtxMayUseFutex.

#include <fixy/Core.h>
#include <fixy/concurrent/SleepRoster.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    ::fixy::concurrent::SleepRoster<1> roster{places.view()};
    roster.post(::foundation::effects::testing::foreground(), ::fixy::none);
    return 0;
}
