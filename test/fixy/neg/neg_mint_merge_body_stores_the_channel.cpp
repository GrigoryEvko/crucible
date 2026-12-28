// Negative-compile test.  This file must fail to compile.
//
// The body of mint_merge captures an object of the caller that can keep a borrow.  The channel ends
// with the call, so a borrow that the body stores there would name a channel that no longer exists
// (the scope of fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the stores of the body.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    ::fixy::FixedArray<int, 1> const items{1};
    ::fixy::View<int const> outside = items.view();
    cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc, Shape::producer_count::constant<1>(),
                          [&outside](auto& /*channel*/, auto consumer, auto producers) noexcept {
                              outside = ::fixy::View<int const>{};
                              static_cast<void>(std::move(consumer).close());
                              static_cast<void>(producers.take_last().expect("one producer").close());
                              std::move(producers).expect_empty("the channel has one producer");
                          });
    return 0;
}
