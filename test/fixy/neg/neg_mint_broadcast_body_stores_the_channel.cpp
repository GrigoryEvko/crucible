// Negative-compile test.  This file must fail to compile.
//
// The body of mint_broadcast captures an object of the caller that can keep a borrow.  The channel ends
// with the call, so a borrow that the body stores there would name a channel that no longer exists
// (the scope of fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the stores of the body.

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    ::fixy::FixedArray<int, 1> const items{1};
    ::fixy::View<int const> outside = items.view();
    cc::mint_broadcast<Shape>(::foundation::effects::testing::test().alloc, Shape::consumer_count::constant<1>(),
                              [&outside](auto& /*channel*/, auto producer, auto consumers) noexcept {
                                  outside = ::fixy::View<int const>{};
                                  static_cast<void>(std::move(producer).close());
                                  static_cast<void>(consumers.take_last().expect("one consumer").close());
                                  std::move(consumers).expect_empty("the channel has one consumer");
                              });
    return 0;
}
