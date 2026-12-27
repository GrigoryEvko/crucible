// Negative-compile test.  This file must fail to compile.
//
// Slot 1 of a central barrier arrives through a seat with no name.  The seat ends with the
// expression, so slot 1 arrives in no second episode, and slot 0 would wait there for ever
// (the end of a seat of fixy/concurrent/Barrier.h).
//
// Expected diagnostic: the use of the deleted arrive_and_wait of a temporary seat, with its
// reason.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

int main() {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    cc::CentralBarrier<cc::Spin, 2> barrier{sizes.view()};
    static_cast<void>(::fixy::thread::run_beside(
        ctx, ::fixy::thread::ThreadOptions{},
        [&barrier](auto const& bg) noexcept {
            barrier.claim_seat(cc::BarrierSlot{1}).expect("slot 1 has a seat").arrive_and_wait(bg);
        },
        [&barrier, &ctx]() noexcept {
            auto seat = barrier.claim_seat(cc::BarrierSlot{0}).expect("slot 0 has a seat");
            seat.arrive_and_wait(ctx);
            seat.arrive_and_wait(ctx);
        }));
    return 0;
}
