// Negative-compile test.  This file must fail to compile.
//
// The body takes an arrival out of the list and discards it with a cast to void.  The arrival
// would end there with no arrive, and the scope of the latch would never end (the end of an
// arrival of fixy/concurrent/CountLatch.h).
//
// Expected diagnostic: the code discards a temporary linear sum.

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
    static_cast<void>(
        cc::mint_count_latch<ParkAtOnce, 2>(ctx, sizes.view(), [](auto& /*latch*/, auto arrivals) noexcept {
            static_cast<void>(arrivals.take_last());
            std::move(arrivals).expect_empty("the latch has one slot");
        }));
    return 0;
}
