// Negative-compile test.  This file must fail to compile.
//
// The body splits a pool that it gives up.  The first pool ends with the expression, and the channel
// still counts it, so the stream would never end (the count of the ends of
// fixy/concurrent/ProducerPool.h).
//
// Expected diagnostic: the use of the deleted split of a temporary pool, with its reason.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::Late<cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>>;
    static_cast<void>(cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc,
                                            Shape::producer_count::constant<0, 1>(),
                                            [](auto& /*channel*/, auto consumer, auto producers, auto pool) noexcept {
                                                auto second = std::move(pool).split();
                                                static_cast<void>(std::move(second).close());
                                                std::move(producers).expect_empty("no producer starts");
                                                static_cast<void>(std::move(consumer).close());
                                            }));
    return 0;
}
