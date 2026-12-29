// Negative-compile test.  This file must fail to compile.
//
// The body splits its pool and discards the second one.  The channel still counts that pool, so the
// stream would never end (the count of the ends of fixy/concurrent/ProducerPool.h).
//
// Expected diagnostic: the ignored value of split, which the class of the pool refuses.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::Late<cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>>;
    static_cast<void>(cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc,
                                            Shape::producer_count::constant<0, 1>(),
                                            [](auto& /*channel*/, auto consumer, auto producers, auto pool) noexcept {
                                                pool.split();
                                                static_cast<void>(std::move(pool).close());
                                                std::move(producers).expect_empty("no producer starts");
                                                static_cast<void>(std::move(consumer).close());
                                            }));
    return 0;
}
