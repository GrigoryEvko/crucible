// Negative-compile test.  This file must fail to compile.
//
// The body withdraws its pool and writes an arm for the proof only.  When a producer still lives, the
// withdrawal gives the pool back, and the code would have no place for it (the withdrawal of
// fixy/concurrent/ProducerPool.h).
//
// Expected diagnostic: no match of the OneOf takes one arm for its two answers.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::Late<cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>>;
    static_cast<void>(cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc,
                                            Shape::producer_count::constant<0, 1>(),
                                            [](auto& /*channel*/, auto consumer, auto producers, auto pool) noexcept {
                                                using AtRest = typename decltype(pool)::AtRest;
                                                std::move(pool).withdraw().match([](AtRest rest) noexcept {
                                                    static_cast<void>(std::move(rest).give_back().close());
                                                });
                                                std::move(producers).expect_empty("no producer starts");
                                                static_cast<void>(std::move(consumer).close());
                                            }));
    return 0;
}
