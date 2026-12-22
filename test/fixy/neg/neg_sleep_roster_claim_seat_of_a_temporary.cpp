// Negative compile test.  This file must fail to compile.
//
// A seat binds its roster.  A roster that is a temporary ends at the end of
// the full expression, so its seat would dangle before its first park.
// claim_seat of an rvalue roster is deleted.
//
// Expected diagnostic: the use of the deleted claim_seat of an rvalue
// roster.

#include <fixy/Core.h>
#include <fixy/concurrent/SleepRoster.h>

int main() {
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    ::fixy::concurrent::SleepRoster<1>{places.view(), ::foundation::os::WaitBudget::zero()}.claim_seat(
        ::fixy::concurrent::RosterWorker{0});
    return 0;
}
