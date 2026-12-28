// A condition of a wait keeps no borrow of its own local for its next call.
//
// Violation: the condition is an rvalue that holds a View by value.  Each call reads
// the View, and then it stores a View of its own array in it.  So the second call reads
// an array that ended with the first one.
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
    ::fixy::concurrent::wait_for<::fixy::concurrent::SpinThenPark<1000>>(
        ctx, events, [&sum, kept = ::fixy::View<int const>{}, turn = 0]() mutable noexcept {
            for (int const number : kept)
                sum += number;
            ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
            ::fixy::View<int const>& second = kept;
            second = local.view();
            return ++turn == 2;
        });
    return sum;
}
