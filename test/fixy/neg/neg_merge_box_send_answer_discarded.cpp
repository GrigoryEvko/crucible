// Negative-compile test.  This file must fail to compile.
//
// A producer sends a Box and does not look at the answer.  A full lane gives the Box back in that
// answer, so the object would end in silence, although no consumer read it (the refusal of
// fixy/concurrent/ChannelEnd.h).
//
// Expected diagnostic: the rule must-consume, which names the answer.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Box = ::fixy::Box<int>;
    using Shape = cc::MergeOf<Box, cc::LaneCells{8}, cc::LaneCount{1}>;
    auto const test = ::foundation::effects::testing::test();
    static_cast<void>(cc::mint_merge<Shape>(
        test.alloc, test.nondet, Shape::producer_count::constant<1>(), [](Box) noexcept {},
        [&test](auto& /*channel*/, auto consumer, auto producers) noexcept {
            auto producer = producers.take_last().expect("the channel has one producer");
            static_cast<void>(producer.try_send(::fixy::mint_box<int>(test.alloc, 1)));
            static_cast<void>(std::move(consumer).close());
            static_cast<void>(std::move(producer).close());
            std::move(producers).expect_empty("the channel has one producer");
        }));
    return 0;
}
