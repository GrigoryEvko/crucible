// A poll of a wait on a latch of two parties keeps no borrow past its call.
//
// Violation: the poll captures a View of the caller by reference, so it could
// leave a View of its own array there.  The wait reads only the types, so this
// poll stores an empty View.
//
// Expected diagnostic: the refused overload of the wait names
// StoresNoBorrowOutside of foundation/core/CaptureStore.h.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PairLatch.h>
#include <foundation/effects/Effect.h>

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::concurrent::PairLatch latch{};
    ::fixy::View<int const> outer{};
    using ParkAtOnce = ::fixy::concurrent::SpinFor<::fixy::concurrent::SpinTime{}>;
    latch.wait<ParkAtOnce>(ctx, [&outer, &latch, &ctx]() noexcept {
        outer = ::fixy::View<int const>{};
        latch.open(ctx);
    });
    return static_cast<int>(outer.size());
}
