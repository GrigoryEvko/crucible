// Negative-compile test.  This file must fail to compile.
//
// The body splits a child from a seat with no name.  The seat ends with the expression, and the
// phaser still counts its party, so the child waits for it for ever (the end of a seat of
// fixy/concurrent/Phaser.h).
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
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    static_cast<void>(cc::mint_phaser<ParkAtOnce, 2>(sizes.view(), [&ctx](auto& /*phaser*/, auto seats) noexcept {
        auto child = seats.take_last().expect("the one slot has a seat").split();
        child.arrive_and_wait(ctx);
        static_cast<void>(std::move(child).arrive_and_leave(ctx));
        std::move(seats).expect_empty("the phaser has one first party");
    }));
    return 0;
}
