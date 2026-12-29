// A condition of a wait gives no borrow of its own local to a callable that it reaches
// through a CallRef.
//
// Violation: the condition captures a CallRef by const reference, and it calls it with
// a View of its own array.  The callable keeps the View in an object of the caller, and
// the type of the CallRef does not show it.
//
// Expected diagnostic: the store twin of the wait names the CallRef
// (calls_erased of foundation/core/TypeParts.h).

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/CallRef.h>
#include <foundation/effects/Effect.h>

int main() {
    ::fixy::concurrent::EventCount events{};
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::View<int const> outer{};
    auto keep = [&outer](::fixy::View<int const> given) noexcept { outer = given; };
    ::fixy::CallRef<void(::fixy::View<int const>) noexcept> const taker{keep};
    using ParkAtOnce = ::fixy::concurrent::SpinFor<::fixy::concurrent::SpinTime{}>;
    ::fixy::concurrent::wait_for<ParkAtOnce>(ctx, events, [&taker]() noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        taker(local.view());
        return true;
    });
    return static_cast<int>(outer.size());
}
