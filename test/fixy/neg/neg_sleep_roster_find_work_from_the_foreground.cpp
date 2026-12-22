// Negative compile test.  This file must fail to compile.
//
// A worker of a roster parks on a futex word when it finds no work, and a
// park blocks the thread.  The foreground context owns no Block, so find_work
// of a seat refuses it and names the gate of the futex.
//
// Expected diagnostic: no candidate of find_work, with a note on
// CtxMayUseFutex.

#include <fixy/Core.h>
#include <fixy/concurrent/SleepRoster.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    ::fixy::concurrent::SleepRoster<1> roster{places.view(), ::foundation::os::WaitBudget::zero()};
    ::fixy::concurrent::SleepRoster<1>::Seat seat = roster.claim_seat(::fixy::concurrent::RosterWorker{0});
    auto const found = seat.find_work(
        ::foundation::effects::testing::foreground(),
        [](::fixy::concurrent::SearchReach /*reach*/) noexcept { return ::fixy::Option<int>{::fixy::some(1)}; });
    static_cast<void>(found);
    std::move(seat).release();
    return 0;
}
