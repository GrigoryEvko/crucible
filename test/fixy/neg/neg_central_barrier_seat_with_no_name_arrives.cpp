// Negative-compile test.  This file must fail to compile.
//
// A slot of a central barrier arrives through a seat with no name.  The seat ends with the
// expression, so the slot arrives in no second episode, and each other slot would wait there for
// ever (the end of a seat of fixy/concurrent/Barrier.h).
//
// Expected diagnostic: the use of the deleted arrive_and_wait of a temporary seat, with its
// reason.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Barrier.h>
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
        cc::mint_central_barrier<ParkAtOnce, 2>(sizes.view(), [&ctx](auto& /*barrier*/, auto seats) noexcept {
            seats.take_last().expect("the one slot has a seat").arrive_and_wait(ctx);
            std::move(seats).expect_empty("the barrier has one slot");
        }));
    return 0;
}
