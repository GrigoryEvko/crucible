// Negative-compile test.  This file must fail to compile.
//
// Each thread owns a pool.  It lets a producer join, and it ends with no close of its pool.  The
// channel would still count the pool, and the consumer would wait for the end of the stream for ever
// (the count of the ends of fixy/concurrent/ProducerPool.h).
//
// Expected diagnostic: the deleted overload of run_beside_rights, whose reason asks for the proof.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::Late<cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{2}>>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(cc::mint_merge<Shape>(
        ::foundation::effects::testing::test().alloc, Shape::producer_count::constant<0, 2>(),
        [&ctx](auto& /*channel*/, auto consumer, auto producers, auto pool) noexcept {
            ::fixy::FixedList<std::remove_cvref_t<decltype(pool)>, 1> pools{};
            static_cast<void>(pools.append(std::move(pool)).expect("the list has one place"));
            auto let_join = [](::fixy::thread::BesideIndex, auto own, auto const&) noexcept {
                auto late = own.open(::foundation::effects::testing::test().nondet).expect("a lane is free");
                static_cast<void>(std::move(late).close());
            };
            ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(pools), let_join,
                                              []() noexcept {});
            std::move(producers).expect_empty("no producer starts");
            static_cast<void>(std::move(consumer).close());
        }));
    return 0;
}
