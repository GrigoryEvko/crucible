// Negative-compile test.  This file must fail to compile.
//
// The program claims the seat of slot 1 of a central barrier and never takes it out of its
// Option.  The seat would end there with no arrival, and slot 0 would wait for ever (the
// end of a seat of fixy/concurrent/Barrier.h).
//
// Expected diagnostic: the Option is a linear sum that ends with its payload.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

int main() {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    cc::CentralBarrier<cc::Spin, 2> barrier{sizes.view()};
    auto seat = barrier.claim_seat(cc::BarrierSlot{0}).expect("slot 0 has a seat");
    auto forgotten = barrier.claim_seat(cc::BarrierSlot{1});
    seat.arrive_and_wait(ctx);
    return 0;
}
