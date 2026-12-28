// Negative-compile test.  This file must fail to compile.
//
// The code takes the one consumer of a broadcast channel out of its list and discards it.  The
// consumer then ends with no close, and the producer waits for it for ever (the ends of
// fixy/concurrent/BroadcastChannel.h).
//
// Expected diagnostic: the rule must-consume, which names the consumer.

#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    static_cast<void>(cc::mint_broadcast<Shape>(::foundation::effects::testing::test().alloc,
                                                Shape::consumer_count::constant<1>(),
                                                [](auto& /*channel*/, auto producer, auto consumers) noexcept {
                                                    static_cast<void>(consumers.take_last());
                                                    std::move(consumers).expect_empty("the channel has one consumer");
                                                    static_cast<void>(std::move(producer).close());
                                                }));
    return 0;
}
