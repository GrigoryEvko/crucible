// A search of a worker of a roster stores no borrow outside its call.
//
// Violation: the search captures a View of the caller by reference, so it could
// leave a View of its own array there.  The door reads only the types, so this
// search stores an empty View.
//
// Expected diagnostic: the refused overload of find_work names
// StoresNoBorrowOutside of foundation/core/CaptureStore.h.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/SleepRoster.h>
#include <foundation/effects/Effect.h>

#include <utility>

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    ::fixy::concurrent::SleepRoster<1> roster{places.view(), ::foundation::os::WaitBudget::zero()};
    ::fixy::concurrent::SleepRoster<1>::Seat seat = roster.claim_seat(::fixy::concurrent::RosterWorker{0});
    ::fixy::View<int const> outer{};
    static_cast<void>(seat.find_work(ctx, [&outer](::fixy::concurrent::SearchReach /*reach*/) noexcept {
        outer = ::fixy::View<int const>{};
        return ::fixy::Option<int>{::fixy::some(1)};
    }));
    std::move(seat).release();
    return static_cast<int>(outer.size());
}
