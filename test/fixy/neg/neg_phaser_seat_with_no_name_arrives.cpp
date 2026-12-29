// Negative-compile test.  This file must fail to compile.
//
// A party arrives through a seat with no name.  The seat ends with the expression, and the phaser
// still counts its party.  So each other party would wait in its next phase for ever (the end of a
// seat of fixy/concurrent/Phaser.h).
//
// Expected diagnostic: the use of the deleted arrive_and_wait of a temporary seat, with its
// reason.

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
        seats.take_last().expect("the one slot has a seat").arrive_and_wait(ctx);
        std::move(seats).expect_empty("the phaser has one first party");
    }));
    return 0;
}
