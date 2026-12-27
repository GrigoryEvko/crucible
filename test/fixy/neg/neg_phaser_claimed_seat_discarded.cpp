// Negative-compile test.  This file must fail to compile.
//
// The program claims the seat of the second party and discards it with a cast to void.  The
// seat would end there while the phaser still counts its party, and the first party would
// wait for ever (the end of a seat of fixy/concurrent/Phaser.h).
//
// Expected diagnostic: the code discards a temporary linear sum.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/Phaser.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    cc::Phaser<cc::Spin, 2> phaser{sizes.view()};
    auto seat = phaser.claim_seat(cc::BarrierSlot{0}).expect("slot 0 has a seat");
    static_cast<void>(phaser.claim_seat(cc::BarrierSlot{1}));
    seat.arrive_and_wait(ctx);
    std::move(seat).arrive_and_leave(ctx);
    return 0;
}
