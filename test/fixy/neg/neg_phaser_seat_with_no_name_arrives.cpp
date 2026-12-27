// Negative-compile test.  This file must fail to compile.
//
// The second party arrives through a seat with no name.  The seat ends with the expression,
// and the phaser still counts its party.  So the first party would wait in its second phase
// for ever (the end of a seat of fixy/concurrent/Phaser.h).
//
// Expected diagnostic: the use of the deleted arrive_and_wait of a temporary seat, with its
// reason.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/Phaser.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    cc::Phaser<cc::Spin, 2> phaser{sizes.view()};
    static_cast<void>(::fixy::thread::run_beside(
        ctx, ::fixy::thread::ThreadOptions{},
        [&phaser](auto const& bg) noexcept {
            phaser.claim_seat(cc::BarrierSlot{1}).expect("slot 1 has a seat").arrive_and_wait(bg);
        },
        [&phaser, &ctx]() noexcept {
            auto seat = phaser.claim_seat(cc::BarrierSlot{0}).expect("slot 0 has a seat");
            seat.arrive_and_wait(ctx);
            seat.arrive_and_wait(ctx);
            std::move(seat).arrive_and_leave(ctx);
        }));
    return 0;
}
