// Negative-compile test.  This file must fail to compile.
//
// The body of the mint asks its channel for the ends one more time.  With two producers the count of
// the items could go back, and a consumer would lose an item.  Only the scope of the mint has the key
// of that door, so the producer opens one time (the ends of fixy/concurrent/BroadcastChannel.h).
//
// Expected diagnostic: the constructor of the key of the scope is private.

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;
    static_cast<void>(cc::mint_broadcast<Shape>(
        ::foundation::effects::testing::test().alloc, Shape::consumer_count::constant<1>(),
        [](auto& channel, auto producer, auto consumers) noexcept {
            [[maybe_unused]] auto again = channel.rights_of_each_slot({});
            static_cast<void>(std::move(producer).close());
            static_cast<void>(consumers.take_last().expect("the channel has one consumer").close());
            std::move(consumers).expect_empty("the channel has one consumer");
        }));
    return 0;
}
