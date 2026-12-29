// Negative-compile test.  This file must fail to compile.
//
// At the exit, close() of a session gives the producer back.  The code drops it, so nobody closes it
// and its EndProof never exists.
//
// Expected diagnostic: the ignored result of close().

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>
#include <utility>

int main() {
    namespace c = ::fixy::concurrent;
    namespace ch = ::fixy::channels;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    using Shape = c::MergeOf<int, c::LaneCells{4}, c::LaneCount{1}>;
    static_cast<void>(
        c::mint_merge<Shape>(ctx.cap().alloc, Shape::producer_count::constant<1>(),
                             [&ctx](auto& channel, auto consumer, auto producers) noexcept {
                                 using Channel = std::remove_cvref_t<decltype(channel)>;
                                 auto sender = ch::mint_substrate_session<Channel, ch::Direction::Producer>(
                                     ctx, producers.take_last().expect("the list holds one producer"));
                                 std::move(sender).template select<1>(ctx).close();
                                 static_cast<void>(std::move(consumer).close());
                                 std::move(producers).expect_empty("the list held one producer");
                             }));
    return 0;
}
