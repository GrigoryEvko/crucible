// Negative-compile test.  This file must fail to compile.
//
// The program splits a child from a seat with no name.  The seat ends with the expression,
// and the phaser still counts its party, so the child waits for it for ever (the end of a
// seat of fixy/concurrent/Phaser.h).
//
// Expected diagnostic: the use of the deleted split of a temporary seat, with its reason.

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
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    cc::Phaser<cc::Spin, 2> phaser{sizes.view()};
    auto child = phaser.claim_seat(cc::BarrierSlot{0}).expect("slot 0 has a seat").split();
    child.arrive_and_wait(ctx);
    std::move(child).arrive_and_leave(ctx);
    return 0;
}
