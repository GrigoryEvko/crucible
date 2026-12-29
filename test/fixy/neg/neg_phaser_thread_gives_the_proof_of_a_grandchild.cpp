// Negative-compile test.  This file must fail to compile.
//
// A thread holds the seat of a child.  It splits that seat again, and it gives back the proof of the
// new child in the place of its own.  The phaser would still count the first child, and each other
// party would wait for it for ever.  The type of a seat counts the splits, so the two proofs have
// two types (the seats of fixy/concurrent/Phaser.h).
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
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    static_cast<void>(cc::mint_phaser<ParkAtOnce, 2>(sizes.view(), [&ctx](auto& /*phaser*/, auto seats) noexcept {
        auto seat = seats.take_last().expect("the one slot has a seat");
        ::fixy::FixedList<decltype(seat.split()), 1> children{};
        static_cast<void>(children.append(seat.split()).expect("the list has room for one child"));
        auto party = [](::fixy::thread::BesideIndex, auto child, auto const& own_ctx) noexcept {
            auto grandchild = child.split();
            return std::move(grandchild).arrive_and_leave(own_ctx);
        };
        ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(children), party,
                                          []() noexcept {});
        static_cast<void>(std::move(seat).arrive_and_leave(ctx));
        std::move(seats).expect_empty("the phaser has one first party");
    }));
    return 0;
}
