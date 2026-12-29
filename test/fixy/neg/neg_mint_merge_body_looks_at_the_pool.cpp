// Negative-compile test.  This file must fail to compile.
//
// The body takes the pool of a merge channel by a reference to const.  It can only look at the pool,
// so the pool ends with no close, and no rule sees the loss (the ends of
// fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason asks for the rights by value.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::Late<cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>>;
    auto body = [](auto& /*channel*/, auto consumer, auto producers, auto const& pool) noexcept {
        static_cast<void>(pool.channel_identity());
        std::move(producers).expect_empty("no producer starts");
        static_cast<void>(std::move(consumer).close());
    };
    static_cast<void>(cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc,
                                            Shape::producer_count::constant<0, 1>(), body));
    return 0;
}
