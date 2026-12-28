// Negative-compile test.  This file must fail to compile.
//
// The thread of a producer pushes one item and returns with no close.  The channel would count that
// producer for ever, so the consumer would wait for an end of the stream that never comes (the ends
// of fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the deleted overload of run_beside_rights, whose reason names the proof.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(
        cc::mint_merge<Shape>(::foundation::effects::testing::test().alloc, Shape::producer_count::constant<2>(),
                              [&ctx](auto& /*channel*/, auto consumer, auto producers) noexcept {
                                  static_cast<void>(std::move(consumer).close());
                                  static_cast<void>(::fixy::thread::run_beside_rights(
                                      ctx, ::fixy::thread::ThreadOptions{}, std::move(producers),
                                      [](::fixy::thread::BesideIndex, auto producer, auto const&) noexcept {
                                          static_cast<void>(producer.try_push(1));
                                      },
                                      []() noexcept {}));
                              }));
    return 0;
}
