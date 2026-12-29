// Negative-compile test.  This file must fail to compile.
//
// The body of mint_count_latch captures an object of the caller that can keep a borrow.  The latch
// ends with the call, so a borrow that the body stores there would name a latch that no longer
// exists (the scope of a latch of fixy/concurrent/CountLatch.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the stores of the body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/CountLatch.h>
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
    cc::mint_count_latch<ParkAtOnce, 2>(ctx, sizes.view(), [&outside, &ctx](auto& /*latch*/, auto arrivals) noexcept {
        outside = ::fixy::View<std::uint32_t const>{};
        static_cast<void>(arrivals.take_last().expect("the one slot has an arrival").arrive(ctx));
        std::move(arrivals).expect_empty("the latch has one slot");
    });
    return 0;
}
