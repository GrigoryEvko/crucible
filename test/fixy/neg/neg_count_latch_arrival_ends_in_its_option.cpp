// Negative-compile test.  This file must fail to compile.
//
// The program claims the arrival of slot 1 and never takes it out of its Option.  The
// arrival would end there with no arrive, and the wait of the latch would never end (the
// end of an arrival of fixy/concurrent/CountLatch.h).
//
// Expected diagnostic: the Option is a linear sum that ends with its payload.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    cc::CountLatch<cc::Spin, 2> latch{sizes.view()};
    latch.claim_arrival(cc::BarrierSlot{0}).expect("slot 0 has an arrival").arrive(ctx);
    auto forgotten = latch.claim_arrival(cc::BarrierSlot{1});
    latch.wait(ctx);
    return 0;
}
