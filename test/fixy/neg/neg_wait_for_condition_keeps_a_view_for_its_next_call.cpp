// A condition of a wait keeps no borrow of its own local for its next call.
//
// Violation: the condition is an rvalue that holds a View by value, and each call can
// write it.  A call could store a View of its own array there, and the next call would
// read an array that ended.  The wait reads only the types, so this condition stores an
// empty View.
//
// Expected diagnostic: the refused overload of the wait names
// StoresNoBorrowOutside of foundation/core/CaptureStore.h.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Effect.h>

int main() {
    ::fixy::concurrent::EventCount events{};
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    int sum = 0;
    ::fixy::concurrent::wait_for<::fixy::concurrent::SpinFor<::fixy::concurrent::SpinTime{}>>(
        ctx, events, [&sum, kept = ::fixy::View<int const>{}, turn = 0]() mutable noexcept {
            for (int const number : kept)
                sum += number;
            kept = ::fixy::View<int const>{};
            return ++turn == 2;
        });
    return sum;
}
