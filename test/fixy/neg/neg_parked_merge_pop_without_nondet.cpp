// Negative-compile test.  This file must fail to compile.
//
// A receive of a merge reads the schedule of its producers, so each receive of a parked merge channel
// takes a context that owns Nondet (CtxReceivesParked).  The context of the receive here owns Block and
// no Nondet.  The same receive with the context of the thread compiles.
//
// Expected diagnostic: the constraint of the receive, which names the context.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace eff = ::foundation::effects;
    namespace cc = ::fixy::concurrent;
    using Shape = cc::ParkedMergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    using WaitCtx =
        eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
    using NoScheduleCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;
    auto body = [](auto& /*channel*/, auto consumer, auto producers) noexcept {
        WaitCtx const ctx{eff::testing::bg()};
        static_cast<void>(producers.take_last().expect("the channel has one producer").close(ctx));
        std::move(producers).expect_empty("the channel has one producer");
        NoScheduleCtx const no_schedule{eff::testing::bg()};
        consumer.try_receive(no_schedule)
            .match([](int) noexcept {}, [](cc::RingEmpty) noexcept {}, [](cc::StreamEnded) noexcept {});
        static_cast<void>(std::move(consumer).close(ctx));
    };
    static_cast<void>(cc::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<1>(), body));
    return 0;
}
