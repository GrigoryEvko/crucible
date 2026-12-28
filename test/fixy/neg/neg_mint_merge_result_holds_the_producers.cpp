// Negative-compile test.  This file must fail to compile.
//
// The body of mint_merge gives the producers back as its result.  The channel and its lanes end with
// the call, so a push of such a producer would write a lane that no longer exists (the scope of
// fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the scope.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>;
    cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc, Shape::producer_count::constant<1>(),
                          [](auto& /*channel*/, auto consumer, auto producers) noexcept {
                              static_cast<void>(std::move(consumer).close());
                              return producers;
                          });
    return 0;
}
