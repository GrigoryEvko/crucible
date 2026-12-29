// Negative-compile test.  This file must fail to compile.
//
// The body takes the consumer of a merge channel by a reference to const.  It can only look at the
// consumer, so the consumer ends with no close, and no rule sees the loss (the ends of
// fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason asks for the rights by value.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    auto body = [](auto& /*channel*/, auto const& consumer, auto producers) noexcept {
        static_cast<void>(consumer.channel_identity());
        static_cast<void>(producers.take_last().expect("the channel has one producer").close());
        std::move(producers).expect_empty("the channel has one producer");
    };
    static_cast<void>(cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc,
                                            Shape::producer_count::constant<1>(), body));
    return 0;
}
