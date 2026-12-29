// Negative-compile test.  This file must fail to compile.
//
// The body closes the pool of a parked merge channel with no context.  The pool can be the last end
// that closes, and the close must then wake a consumer that waits.  That wake is a system call, so
// the door takes the context of its thread (the pool of fixy/concurrent/ParkedMergeChannel.h).
//
// Expected diagnostic: no close of the pool takes no argument.

#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::Late<cc::ParkedMergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(
        cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc, Shape::producer_count::constant<0, 1>(),
                              [&ctx](auto& /*channel*/, auto consumer, auto producers, auto pool) noexcept {
                                  static_cast<void>(std::move(pool).close());
                                  std::move(producers).expect_empty("no producer starts");
                                  static_cast<void>(std::move(consumer).close(ctx));
                              }));
    return 0;
}
