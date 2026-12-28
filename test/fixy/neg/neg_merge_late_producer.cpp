// Negative-compile test.  This file must fail to compile.
//
// The first producer of a merge channel pushes and closes, and the consumer drains the channel to
// the end of its stream.  Then the code opens one more producer.  Its push would answer true, and no
// receive would take the item.  A merge channel has no door that opens a producer (the ends of
// fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: no overload of with_producer takes the channel.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;
    auto const nondet = ::foundation::effects::testing::test().nondet;
    static_cast<void>(cc::mint_merge<Shape>(
        ::foundation::effects::testing::test().alloc, Shape::producer_count::constant<1>(),
        [nondet](auto& channel, auto consumer, auto producers) noexcept {
            auto first = producers.take_last().expect("the channel has one producer");
            static_cast<void>(first.try_push(1));
            static_cast<void>(std::move(first).close());
            bool has_ended = false;
            while (!has_ended)
                consumer.try_receive(nondet).match([](int) noexcept {}, [](cc::RingEmpty) noexcept {},
                                                   [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
            static_cast<void>(std::move(consumer).close());
            std::move(producers).expect_empty("the channel has one producer");
            static_cast<void>(cc::with_producer(channel, nondet, [](auto late) noexcept { return late.try_push(2); }));
        }));
    return 0;
}
