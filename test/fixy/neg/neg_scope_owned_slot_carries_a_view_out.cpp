// Negative-compile test.  This file must fail to compile.
//
// The mint owns a body that the caller gives up, so that body can change an object that it holds by
// value.  This one gives such an object back.  It could hold a View of the channel or of a local of the
// body, which end with the call, and its type does not tell that it holds none (the body of a scope of
// fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the result of the body.

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    using Slot = ::fixy::Option<::fixy::View<int const>>;
    static_cast<void>(cc::mint_broadcast<Shape>(
        ::foundation::effects::testing::test().alloc, Shape::consumer_count::constant<1>(),
        [slot = Slot{::fixy::none}](auto& /*channel*/, auto producer, auto consumers) mutable noexcept {
            static_cast<void>(std::move(producer).close());
            static_cast<void>(consumers.take_last().expect("one consumer").close());
            std::move(consumers).expect_empty("the channel has one consumer");
            return slot;
        }));
    return 0;
}
