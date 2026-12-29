// Negative-compile test.  This file must fail to compile.
//
// The last arrival of each thread is arrive_and_wait, which keeps the seat.  The seat would end
// there with its thread, and a participant that arrives in one episode more would wait for ever (the
// end of a seat of fixy/concurrent/Barrier.h).
//
// Expected diagnostic: the deleted overload of run_beside_rights, whose reason asks for the proof.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    static_cast<void>(
        cc::mint_tree_barrier<ParkAtOnce, 2>(sizes.view(), [&ctx](auto& /*barrier*/, auto seats) noexcept {
            auto participant = [](::fixy::thread::BesideIndex, auto seat, auto const& own_ctx) noexcept {
                seat.arrive_and_wait(own_ctx);
            };
            ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(seats), participant,
                                              []() noexcept {});
        }));
    return 0;
}
