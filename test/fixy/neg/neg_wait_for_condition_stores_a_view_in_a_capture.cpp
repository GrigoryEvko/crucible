// A condition of a wait on an event count stores no borrow outside its call.
//
// Violation: the condition captures a View of the caller by reference, and it
// writes a View of its own array through a second name of the object.
//
// Expected diagnostic: the store twin of the wait names StoresNoBorrowOutside of
// foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

int main() {
    ::fixy::concurrent::EventCount events{};
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::foundation::core::View<int const> outer{};
    ::fixy::concurrent::wait_for<::fixy::concurrent::SpinThenPark<1000>>(ctx, events, [&outer]() noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        ::foundation::core::View<int const>& second = outer;
        second = local.view();
        return true;
    });
    return static_cast<int>(outer.size());
}
