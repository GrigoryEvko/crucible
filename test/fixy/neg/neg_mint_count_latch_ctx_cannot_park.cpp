// Negative-compile test.  This file must fail to compile.
//
// The latch parks its waiters, and the mint waits until the latch is open.  The context of the call
// owns no Block, so it cannot park (CtxFitsCountLatch of fixy/concurrent/CountLatch.h).
//
// Expected diagnostic: no overload of the mint takes the context.

#include <fixy/Core.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>> const ctx{eff::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    static_cast<void>(
        cc::mint_count_latch<ParkAtOnce, 2>(ctx, sizes.view(), [](auto& /*latch*/, auto arrivals) noexcept {
            auto arrival = arrivals.take_last().expect("the one slot has an arrival");
            std::move(arrivals).expect_empty("the latch has one slot");
            eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>> const wake_ctx{eff::testing::bg()};
            static_cast<void>(std::move(arrival).arrive(wake_ctx));
        }));
    return 0;
}
