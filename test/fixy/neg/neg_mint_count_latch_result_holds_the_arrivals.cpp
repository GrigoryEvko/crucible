// Negative-compile test.  This file must fail to compile.
//
// The body of mint_count_latch gives the arrivals back as its result.  The latch ends with the call,
// so each arrival would name a latch that no longer exists (the scope of a latch of
// fixy/concurrent/CountLatch.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the scope.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    cc::mint_count_latch<ParkAtOnce, 2>(ctx, sizes.view(),
                                        [](auto& /*latch*/, auto arrivals) noexcept { return arrivals; });
    return 0;
}
