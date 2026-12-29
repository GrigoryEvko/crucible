// Negative-compile test.  This file must fail to compile.
//
// The holder of the proof that no producer lives opens a producer through that proof.  The proof
// would then be false, and an empty ring would no longer say that no item comes (the withdrawal of
// fixy/concurrent/ProducerPool.h).
//
// Expected diagnostic: ProducersAtRest has no member with the name open.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::Late<cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>>;
    auto const nondet = ::foundation::effects::testing::test().nondet;
    static_cast<void>(
        cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc, Shape::producer_count::constant<0, 1>(),
                              [nondet](auto& /*channel*/, auto consumer, auto producers, auto pool) noexcept {
                                  using Pool = decltype(pool);
                                  std::move(pool).withdraw().match(
                                      [nondet](typename Pool::AtRest rest) noexcept {
                                          auto producer = rest.open(nondet).expect("the lane is free");
                                          static_cast<void>(std::move(producer).close());
                                          static_cast<void>(std::move(rest).give_back().close());
                                      },
                                      [](Pool same) noexcept { static_cast<void>(std::move(same).close()); });
                                  std::move(producers).expect_empty("no producer starts");
                                  static_cast<void>(std::move(consumer).close());
                              }));
    return 0;
}
