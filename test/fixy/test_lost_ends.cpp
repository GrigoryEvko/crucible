// An end of a broadcast channel or of a merge channel, or a pool of a merge channel, that is lost with no
// close ends the process, while the other side of the channel waits for it.
//
//   A holder whose own && member returns early loses the end, and no rule sees it (the end of a right of
//   fixy/concurrent/SlotScope.h).  The holder stands on a thread of its own.  The other side parks at once
//   in each wait, and nobody else wakes it.  Without the end of the process it sleeps for ever, and the body
//   of the mint never returns.
//
//   Each case runs in a child process.  The wait for the child has a limit, and a child that still runs at
//   the limit fails the test.
//
//     lose_the_broadcast_producer   The consumer waits for the end of the stream
//     lose_the_broadcast_consumer   The producer waits for room in a full ring
//     lose_the_merge_producer       The consumer waits for the end of the stream, for a channel of values, a
//                                   channel of Boxes and the parked channel
//     lose_the_merge_consumer       The producer waits for room in a full lane, for a channel of values and
//                                   the parked channel
//     lose_the_pool                 The consumer waits for the end of a stream that only a pool keeps open

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/ProducerPool.h>
#include <fixy/os/Process.h>

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Abort.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace process = ::fixy::process;
using ::slot_rig::ParkAtOnce;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
using Box = ::fixy::Box<Item>;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;
// A child that ends the process does so in some milliseconds.
constexpr process::WaitLimit kLimit{10000};

// Runs the body in a child, which must end by SIGABRT with the text before the limit.
template <class Body>
void expect_end(::fixy::check::Tally& checks, ::fixy::TextView name, Body&& body, ::fixy::TextView text) noexcept {
    process::Child child =
        process::spawn_child(kTest, static_cast<Body&&>(body)).expect("the test starts a child for each case");
    process::ChildReport const report =
        process::wait_within(std::move(child), kLimit).expect("the test waits for its child");
    bool const is_ended =
        report.is_signaled_by(::foundation::os::kAbortSignal) && ::fixy::find(report.output(), text).is_some();
    if (!is_ended) {
        ::fixy::report(::fixy::Sink::Err, "{}: the child {}, and it wrote:\n{}\n", name,
                       report.is_ended_at_limit() ? ::fixy::TextView{"still ran at the limit"}
                                                  : ::fixy::TextView{"ended in a different way"},
                       report.output());
    }
    CRUCIBLE_TEST_EXPECT(checks, is_ended);
}

// A holder whose member returns early, so its end is lost and no rule sees it.
template <class End>
struct ForgetfulHolder final {
    End end;

    template <class Close>
    void finish(bool is_early, Close const& close) && noexcept {
        if (is_early) return;
        close(std::move(end));
    }
};

// Closes an end of each channel.  Only an end of the parked channel takes the context.
template <class Ctx, class End>
void close_end(Ctx const& ctx, End end) noexcept {
    if constexpr (requires { std::move(end).close(ctx); }) {
        static_cast<void>(std::move(end).close(ctx));
    } else {
        static_cast<void>(std::move(end).close());
    }
}

// Loses the end on a thread of its own after is_time gives true there, and runs the waiting side here.
template <class End, class IsTime, class Waiting>
void lose_beside(WorkerCtx const& ctx, End end, IsTime is_time, Waiting waiting) noexcept {
    ::slot_rig::run_two_sides(
        ctx,
        [is_time, own = std::move(end)](auto const& own_ctx) mutable noexcept {
            while (!is_time())
                CRUCIBLE_SPIN_PAUSE;
            ForgetfulHolder holder{std::move(own)};
            std::move(holder).finish(true, [&own_ctx](End kept) noexcept { close_end(own_ctx, std::move(kept)); });
        },
        std::move(waiting));
}

using Broadcast = c::BroadcastOf<Item, c::LaneCells{4}, c::LaneCount{2}>;

// The group of the consumers does not show its waiters.  So the consumer tells that its wait comes next.
void lose_the_broadcast_producer() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::Atomic<bool> is_waiting{false};
    c::GroupEventCount items{};
    auto body = [&ctx, &is_waiting, &items](auto&, auto producer, auto consumers) noexcept {
        auto consumer = consumers.take_last().expect("the list holds one consumer");
        lose_beside(
            ctx, std::move(producer), [&is_waiting]() noexcept { return is_waiting.load_acquire(); },
            [&ctx, &is_waiting, &items, own = std::move(consumer)]() mutable noexcept {
                is_waiting.store_release(true);
                static_cast<void>(own.template receive_waiting<ParkAtOnce>(ctx, items));
                static_cast<void>(std::move(own).close());
            });
        std::move(consumers).expect_empty("the list held one consumer");
    };
    static_cast<void>(
        c::mint_broadcast<Broadcast>(eff::testing::test().alloc, Broadcast::consumer_count::constant<1>(), body));
}

// A producer of this channel has no door that waits for room.  So a program counts the items that the consumer
// took, and the producer of a full ring sleeps until the count moves.
void lose_the_broadcast_consumer() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    c::EventCount room{};
    ::fixy::Atomic<Item> taken{0};
    auto body = [&ctx, &room, &taken](auto&, auto producer, auto consumers) noexcept {
        auto consumer = consumers.take_last().expect("the list holds one consumer");
        lose_beside(
            ctx, std::move(consumer), [&room]() noexcept { return room.has_waiters(kNondet); },
            [&ctx, &room, &taken, own = std::move(producer)]() mutable noexcept {
                Item sent = 0;
                while (own.try_push(sent))
                    ++sent;
                CRUCIBLE_TEST_ASSERT(kTest, sent == 4);
                c::wait_for<ParkAtOnce>(ctx, room, [&taken]() noexcept { return taken.load_acquire() != 0; });
                static_cast<void>(std::move(own).close());
            });
        std::move(consumers).expect_empty("the list held one consumer");
    };
    static_cast<void>(
        c::mint_broadcast<Broadcast>(eff::testing::test().alloc, Broadcast::consumer_count::constant<1>(), body));
}

// Mints a channel of one producer for each of the shapes.
template <class Shape, class Body>
void mint(Body const& body) noexcept {
    auto const count = Shape::producer_count::template constant<1>();
    if constexpr (c::ChannelBox<typename Shape::item_type>) {
        static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, kNondet, count, [](Box) noexcept {}, body));
    } else {
        static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, count, body));
    }
}

template <class T>
using Merge = c::MergeOf<T, c::LaneCells{4}, c::LaneCount{1}>;
using Parked = c::ParkedMergeOf<Item, c::LaneCells{4}, c::LaneCount{1}>;

template <class T>
void lose_the_merge_producer() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    c::EventCount items{};
    mint<Merge<T>>([&ctx, &items](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the list holds one producer");
        lose_beside(
            ctx, std::move(producer), [&items]() noexcept { return items.has_waiters(kNondet); },
            [&ctx, &items, own = std::move(consumer)]() mutable noexcept {
                static_cast<void>(own.template receive_waiting<ParkAtOnce>(ctx, items, kNondet));
                static_cast<void>(std::move(own).close());
            });
        std::move(producers).expect_empty("the list held one producer");
    });
}

void lose_the_merge_consumer() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    c::EventCount room{};
    mint<Merge<Item>>([&ctx, &room](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the list holds one producer");
        lose_beside(
            ctx, std::move(consumer), [&room]() noexcept { return room.has_waiters(kNondet); },
            [&ctx, &room, own = std::move(producer)]() mutable noexcept {
                for (Item item = 0; item < 5; ++item)
                    c::push_waiting<ParkAtOnce>(ctx, own, room, item);
                static_cast<void>(std::move(own).close());
            });
        std::move(producers).expect_empty("the list held one producer");
    });
}

// No producer lives, and the pool alone keeps the stream open.
void lose_the_pool() noexcept {
    using Shape = c::Late<Merge<Item>>;
    WorkerCtx const ctx{eff::testing::bg()};
    c::EventCount items{};
    auto body = [&ctx, &items](auto&, auto consumer, auto producers, auto pool) noexcept {
        lose_beside(
            ctx, std::move(pool), [&items]() noexcept { return items.has_waiters(kNondet); },
            [&ctx, &items, own = std::move(consumer)]() mutable noexcept {
                static_cast<void>(own.template receive_waiting<ParkAtOnce>(ctx, items, kNondet));
                static_cast<void>(std::move(own).close());
            });
        std::move(producers).expect_empty("the channel starts with no producer");
    };
    static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<0, 1>(), body));
}

// A wait of a parked end has its count in the channel.  So the end that waits tells that its wait comes next.
void lose_the_parked_producer() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::Atomic<bool> is_waiting{false};
    mint<Parked>([&ctx, &is_waiting](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the list holds one producer");
        lose_beside(
            ctx, std::move(producer), [&is_waiting]() noexcept { return is_waiting.load_acquire(); },
            [&ctx, &is_waiting, own = std::move(consumer)]() mutable noexcept {
                is_waiting.store_release(true);
                static_cast<void>(own.template receive_waiting<ParkAtOnce>(ctx));
                static_cast<void>(std::move(own).close(ctx));
            });
        std::move(producers).expect_empty("the list held one producer");
    });
}

void lose_the_parked_consumer() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::Atomic<bool> is_waiting{false};
    mint<Parked>([&ctx, &is_waiting](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the list holds one producer");
        lose_beside(
            ctx, std::move(consumer), [&is_waiting]() noexcept { return is_waiting.load_acquire(); },
            [&ctx, &is_waiting, own = std::move(producer)]() mutable noexcept {
                for (Item item = 0; item < 4; ++item)
                    CRUCIBLE_TEST_ASSERT(kTest, own.try_push(ctx, item));
                is_waiting.store_release(true);
                static_cast<void>(own.template send_waiting<ParkAtOnce>(ctx, Item{4}));
                static_cast<void>(std::move(own).close(ctx));
            });
        std::move(producers).expect_empty("the list held one producer");
    });
}

constexpr ::fixy::TextView kBroadcastProducer{"the producer of a broadcast channel ended with no close"};
constexpr ::fixy::TextView kBroadcastConsumer{"a consumer of a broadcast channel ended with no close"};
constexpr ::fixy::TextView kMergeProducer{"a producer of a merge channel ended with no close"};
constexpr ::fixy::TextView kMergeConsumer{"the consumer of a merge channel ended with no close"};
constexpr ::fixy::TextView kMergePool{"a pool of a merge channel ended with no close"};

}  // namespace

int main() {
    // The children start while the test has one thread.
    ::fixy::check::run_counted_checks(kTest, "test_lost_ends", [](::fixy::check::Tally& checks) noexcept {
        expect_end(checks, "a broadcast producer", lose_the_broadcast_producer, kBroadcastProducer);
        expect_end(checks, "a broadcast consumer", lose_the_broadcast_consumer, kBroadcastConsumer);
        expect_end(checks, "a merge producer", lose_the_merge_producer<Item>, kMergeProducer);
        expect_end(checks, "a merge producer of Boxes", lose_the_merge_producer<Box>, kMergeProducer);
        expect_end(checks, "a merge consumer", lose_the_merge_consumer, kMergeConsumer);
        expect_end(checks, "a pool of a merge channel", lose_the_pool, kMergePool);
        expect_end(checks, "a parked merge producer", lose_the_parked_producer, kMergeProducer);
        expect_end(checks, "a parked merge consumer", lose_the_parked_consumer, kMergeConsumer);
    });
    ::fixy::check::pass(kTest, "test_lost_ends: PASSED\n");
    return 0;
}
