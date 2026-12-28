// Negative-compile test.  This file must fail to compile.
//
// Two calls of the mint build two channels of one shape, one inside the body of the other.  The inner
// body takes the consumer of the outer channel, to put it in the place of its own consumer.  That
// position would read the ring of one channel and publish into the count line of the other one (the
// ends of fixy/concurrent/BroadcastChannel.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the captures of the body.

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;
    auto const alloc = ::foundation::effects::testing::test().alloc;
    static_cast<void>(cc::mint_broadcast<Shape>(
        alloc, Shape::consumer_count::constant<1>(), [alloc](auto&, auto producer, auto consumers) noexcept {
            auto first = consumers.take_last().expect("the first channel has one consumer");
            static_cast<void>(cc::mint_broadcast<Shape>(
                alloc, Shape::consumer_count::constant<1>(),
                [&first](auto& /*channel*/, auto other_producer, auto other_consumers) noexcept {
                    auto second = other_consumers.take_last().expect("the second channel has one consumer");
                    decltype(second) taken{std::move(first)};
                    static_cast<void>(std::move(taken).close());
                    static_cast<void>(std::move(second).close());
                    static_cast<void>(std::move(other_producer).close());
                    std::move(other_consumers).expect_empty("the second channel has one consumer");
                }));
            static_cast<void>(std::move(producer).close());
            std::move(consumers).expect_empty("the first channel has one consumer");
        }));
    return 0;
}
