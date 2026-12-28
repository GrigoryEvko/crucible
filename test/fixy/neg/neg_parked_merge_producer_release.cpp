// Negative-compile test.  This file must fail to compile.
//
// The producer of a parked merge channel is the one right to its lane, and the end of the stream
// counts it.  So it has close and no release: a producer that ended with no close would keep the
// consumer in its wait for ever.  The same body with close compiles.
//
// Expected diagnostic: the producer has no member release.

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
        static_cast<void>(std::move(producer).release());
        static_cast<void>(std::move(consumer).close(ctx));
    };
    static_cast<void>(cc::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<1>(), body));
    return 0;
}
