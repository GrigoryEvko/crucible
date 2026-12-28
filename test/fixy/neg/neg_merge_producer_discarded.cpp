// Negative-compile test.  This file must fail to compile.
//
// The code takes the one producer of a merge channel out of its list and discards it.  The producer
// then ends with no close, and the stream never ends (the ends of fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the rule must-consume, which names the producer.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    static_cast<void>(cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc,
                                            Shape::producer_count::constant<1>(),
                                            [](auto& /*channel*/, auto consumer, auto producers) noexcept {
                                                static_cast<void>(producers.take_last());
                                                std::move(producers).expect_empty("the channel has one producer");
                                                static_cast<void>(std::move(consumer).close());
                                            }));
    return 0;
}
