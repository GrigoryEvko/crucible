// Negative-compile test.  This file must fail to compile.
//
// The body of mint_broadcast gives its producer back as the result.  The channel ends with the call, so
// a push through that producer would write into a ring that no longer exists (the scope of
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
    cc::mint_broadcast<Shape>(::foundation::effects::testing::test().alloc, Shape::consumer_count::constant<1>(),
                              [](auto& /*channel*/, auto producer, auto consumers) noexcept {
                                  static_cast<void>(consumers.take_last().expect("one consumer").close());
                                  std::move(consumers).expect_empty("the channel has one consumer");
                                  return producer;
                              });
    return 0;
}
