// Negative-compile test.  This file must fail to compile.
//
// The close of the last producer of a parked merge channel must wake a consumer that waits for an item,
// and a wake needs the context of the thread.  A close with no context is the close of the plain
// channel, which wakes nobody, so the parked producer has no such door.
//
// Expected diagnostic: no close of the producer takes zero arguments.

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
    auto body = [](auto& /*channel*/, auto consumer, auto producers) noexcept {
        WaitCtx const ctx{eff::testing::bg()};
        auto producer = producers.take_last().expect("the channel has one producer");
        std::move(producers).expect_empty("the channel has one producer");
        static_cast<void>(std::move(producer).close());
        static_cast<void>(std::move(consumer).close(ctx));
    };
    static_cast<void>(cc::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<1>(), body));
    return 0;
}
