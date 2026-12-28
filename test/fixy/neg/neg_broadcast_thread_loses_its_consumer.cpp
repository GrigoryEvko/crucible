// Negative-compile test.  This file must fail to compile.
//
// The thread of a consumer receives one item and returns with no close.  The producer would wait for
// that consumer as soon as the ring is full, and it would wait for ever (the ends of
// fixy/concurrent/BroadcastChannel.h).
//
// Expected diagnostic: the deleted overload of run_beside_rights, whose reason names the proof.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(
        cc::mint_broadcast<Shape>(::foundation::effects::testing::test().alloc, Shape::consumer_count::constant<2>(),
                                  [&ctx](auto& /*channel*/, auto producer, auto consumers) noexcept {
                                      static_cast<void>(std::move(producer).close());
                                      static_cast<void>(::fixy::thread::run_beside_rights(
                                          ctx, ::fixy::thread::ThreadOptions{}, std::move(consumers),
                                          [](::fixy::thread::BesideIndex, auto consumer, auto const&) noexcept {
                                              static_cast<void>(consumer.try_receive());
                                          },
                                          []() noexcept {}));
                                  }));
    return 0;
}
