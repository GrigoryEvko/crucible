// A poll of a wait on a latch of two parties keeps no borrow past its call.
//
// Violation: the poll captures a View of the caller by reference, and it writes
// a View of its own array through a second name of the object.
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
    latch.wait<::fixy::concurrent::SpinThenPark<0>>(ctx, [&outer, &latch, &ctx]() noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        ::fixy::View<int const>& second = outer;
        second = local.view();
        latch.open(ctx);
    });
    return static_cast<int>(outer.size());
}
