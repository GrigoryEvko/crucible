// Negative compile test.  This file must fail to compile.
//
// A worker of a roster parks on a futex word when it finds no work, and a
// park blocks the thread.  The foreground context owns no Block, so find_work
// refuses it and names the gate of the futex.
//
// Expected diagnostic: no candidate of find_work, with a note on
// CtxMayUseFutex.

#include <fixy/Core.h>
#include <fixy/concurrent/SleepRoster.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    ::fixy::concurrent::SleepRoster<1> roster{places.view()};
    auto const found =
        roster.find_work(::foundation::effects::testing::foreground(), ::fixy::concurrent::RosterWorker{0},
                         []() noexcept { return ::fixy::Option<int>{::fixy::some(1)}; });
    static_cast<void>(found);
    return 0;
}
