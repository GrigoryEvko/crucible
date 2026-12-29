// Negative-compile test.  This file must fail to compile.
//
// The body takes the producer of a broadcast channel by a reference to const.  It can only look at
// the producer, so the producer ends with no close, and no rule sees the loss (the end of a right of
// fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason asks for the rights by value.

#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    auto body = [](auto& /*channel*/, auto const& producer, auto consumers) noexcept {
        static_cast<void>(sizeof(producer));
        static_cast<void>(consumers.take_last().expect("the channel has one consumer").close());
        std::move(consumers).expect_empty("the channel has one consumer");
    };
    static_cast<void>(cc::mint_broadcast<Shape>(::foundation::effects::testing::test().alloc,
                                                Shape::consumer_count::constant<1>(), body));
    return 0;
}
