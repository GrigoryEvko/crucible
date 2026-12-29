// Negative-compile test.  This file must fail to compile.
//
// The body of mint_central_barrier captures an object of the caller that can keep a borrow.  The
// barrier ends with the call, so a borrow that the body stores there would name a barrier that no
// longer exists (the scope of fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the stores of the body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    ::fixy::View<std::uint32_t const> outside = sizes.view();
    cc::mint_central_barrier<ParkAtOnce, 2>(sizes.view(), [&outside, &ctx](auto& /*barrier*/, auto seats) noexcept {
        outside = ::fixy::View<std::uint32_t const>{};
        static_cast<void>(seats.take_last().expect("the one slot has a seat").arrive_and_end(ctx));
        std::move(seats).expect_empty("the barrier has one slot");
    });
    return 0;
}
