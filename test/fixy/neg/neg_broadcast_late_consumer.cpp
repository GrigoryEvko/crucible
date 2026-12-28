// Negative-compile test.  This file must fail to compile.
//
// The producer of a broadcast channel already pushed, and the code then opens one more consumer.  It
// would start in the middle of the stream, and the producer would not wait for it.  A broadcast
// channel has no door that opens a side (the ends of fixy/concurrent/BroadcastChannel.h).
//
// Expected diagnostic: no overload of with_consumer takes the channel.

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;
    static_cast<void>(cc::mint_broadcast<Shape>(
        ::foundation::effects::testing::test().alloc, Shape::consumer_count::constant<1>(),
        [](auto& channel, auto producer, auto consumers) noexcept {
            static_cast<void>(producer.try_push(1));
            static_cast<void>(
                cc::with_consumer(channel, [](auto late) noexcept { static_cast<void>(late.try_receive()); }));
            static_cast<void>(std::move(producer).close());
            static_cast<void>(consumers.take_last().expect("the channel has one consumer").close());
            std::move(consumers).expect_empty("the channel has one consumer");
        }));
    return 0;
}
