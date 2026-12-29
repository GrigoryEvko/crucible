// Negative-compile test.  This file must fail to compile.
//
// The thread of a first party splits a child, and it gives back the proof of the child in the place
// of its own.  The phaser would still count the first party, and each other party would wait for it
// for ever (the seats of fixy/concurrent/Phaser.h).
//
// Expected diagnostic: the deleted overload of run_beside_rights, whose reason asks for the proof.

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
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    static_cast<void>(cc::mint_phaser<ParkAtOnce, 2>(sizes.view(), [&ctx](auto& /*phaser*/, auto seats) noexcept {
        auto party = [](::fixy::thread::BesideIndex, auto seat, auto const& own_ctx) noexcept {
            auto child = seat.split();
            return std::move(child).arrive_and_leave(own_ctx);
        };
        ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(seats), party,
                                          []() noexcept {});
    }));
    return 0;
}
