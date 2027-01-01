#pragma once

// The walks and the race of a merge channel with a pool (fixy/concurrent/ProducerPool.h), for
// test_merge_late_join and test_parked_late_join.  Each of the two gives its shape.
//
//   walk_the_lanes       A pool opens producers up to the count of the lanes.  A closed producer
//                        gives its lane back, and its items stay ahead of those of the next one.
//                        The count of the live producers follows each open and each close.
//   walk_an_empty_start  A channel starts with no producer, and its stream stays open until the
//                        last pool closes.
//   walk_the_withdrawal  A pool gives the proof only when no producer and no other pool lives.
//                        The proof gives the items that are left, and then it says Drained.
//   lose_the_pool        A pool ends with no close, and its destructor ends the process.  In
//                        test_lost_ends, the consumer waits at that time.
//   race_the_joins       Four threads own a pool each.  Each one lets producers join in turn, through
//                        fewer lanes than threads.  Each item comes one time, in the order of its
//                        producer, and then the end of the stream.
//
// test_model_merge_late_join searches the orders of the joins and of the closes.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ProducerPool.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include "slot_rig.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace late_join_rig {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::slot_rig::ParkAtOnce;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
using Box = ::fixy::Box<Item>;
inline constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
inline constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;
inline constexpr c::LaneCells kCells{4};
inline constexpr c::LaneCount kMostLanes{8};

// The item of a number, and its number again.
template <class T>
[[nodiscard]] T item_of(Item number) noexcept {
    if constexpr (c::ChannelBox<T>) {
        return ::fixy::mint_box<Item>(eff::testing::test().alloc, number);
    } else {
        return number;
    }
}
[[nodiscard]] inline Item number_of(Item number) noexcept { return number; }
[[nodiscard]] inline Item number_of(Box const& box) noexcept { return *box; }

// The doors of the two shapes under one name.  An end of a parked channel takes the context of its
// thread.
template <class End>
[[nodiscard]] auto close(WorkerCtx const& ctx, End end) noexcept {
    if constexpr (End::channel_type::wakes_its_waiters) {
        return std::move(end).close(ctx);
    } else {
        return std::move(end).close();
    }
}
template <class T, class Producer>
void send(WorkerCtx const& ctx, Producer& producer, Item number) noexcept {
    if constexpr (Producer::channel_type::wakes_its_waiters) {
        static_cast<void>(
            producer.template send_waiting<ParkAtOnce>(ctx, item_of<T>(number))
                .match([](c::ItemTaken) noexcept { return true; },
                       [](auto /*refusal*/) noexcept -> bool { ::fixy::fatal("the consumer receives to the end"); }));
    } else if constexpr (c::ChannelBox<T>) {
        ::fixy::Option<T> pending = producer.try_push(item_of<T>(number));
        while (pending.is_some()) {
            CRUCIBLE_SPIN_PAUSE;
            pending = producer.try_push(std::move(pending).expect("the loop holds a Box that no lane took"));
        }
    } else {
        while (!producer.try_push(number))
            CRUCIBLE_SPIN_PAUSE;
    }
}

// The number of the next item, kEmpty or kEnd.
inline constexpr Item kEmpty = ~Item{0};
inline constexpr Item kEnd = ~Item{1};
template <class Consumer>
[[nodiscard]] Item receive(WorkerCtx const& ctx, Consumer& consumer) noexcept {
    auto received = [&]() noexcept {
        if constexpr (Consumer::channel_type::wakes_its_waiters) {
            return consumer.try_receive(ctx);
        } else {
            return consumer.try_receive(kNondet);
        }
    }();
    return std::move(received).match([](auto item) noexcept { return number_of(item); },
                                     [](c::RingEmpty) noexcept { return kEmpty; },
                                     [](c::StreamEnded) noexcept { return kEnd; });
}

// The number of the next item that a proof of a withdrawal gives, or kEmpty when it says Drained.
template <class AtRest, class Consumer>
[[nodiscard]] Item receive_at_rest(WorkerCtx const& ctx, AtRest& rest, Consumer& consumer) noexcept {
    auto const number_or_empty = [](auto answer) noexcept {
        return std::move(answer).match([](auto item) noexcept { return number_of(item); },
                                       [](c::Drained) noexcept { return kEmpty; });
    };
    if constexpr (Consumer::channel_type::wakes_its_waiters) {
        return number_or_empty(rest.receive(consumer, ctx));
    } else {
        return number_or_empty(rest.receive(consumer, kNondet));
    }
}

// Calls the mint of a shape of values or of Boxes.  Each Box reaches a receive.
template <class Shape, class Body>
void mint(typename Shape::producer_count count, Body&& body) noexcept {
    if constexpr (c::ChannelBox<typename Shape::item_type>) {
        auto const on_rest = [](Box) noexcept { ::fixy::fatal("the consumer received each Box"); };
        static_cast<void>(
            c::mint_merge<Shape>(eff::testing::test().alloc, kNondet, count, on_rest, static_cast<Body&&>(body)));
    } else {
        static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, count, static_cast<Body&&>(body)));
    }
}

template <class Shape>
void walk_the_lanes() noexcept {
    using T = typename Shape::item_type;
    auto body = [](auto&, auto consumer, auto producers, auto pool) noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        CRUCIBLE_TEST_ASSERT(kTest, pool.count_live_producers(kNondet) == 1);
        auto first = producers.take_last().expect("the channel has one first producer");
        auto second = pool.open(kNondet).expect("the second lane is free");
        pool.open(kNondet).expect_none("each of the two lanes has a producer");
        CRUCIBLE_TEST_ASSERT(kTest, pool.count_live_producers(kNondet) == 2);
        send<T>(ctx, first, 1);
        send<T>(ctx, first, 2);
        static_cast<void>(close(ctx, std::move(first)));
        CRUCIBLE_TEST_ASSERT(kTest, pool.count_live_producers(kNondet) == 1);
        // The lane of the first producer is the one free lane, and it still holds two items.
        auto third = pool.open(kNondet).expect("the first lane is free again");
        send<T>(ctx, third, 3);
        send<T>(ctx, third, 4);
        CRUCIBLE_TEST_ASSERT(kTest, receive(ctx, consumer) == 1 && receive(ctx, consumer) == 2);
        CRUCIBLE_TEST_ASSERT(kTest, receive(ctx, consumer) == 3 && receive(ctx, consumer) == 4);
        send<T>(ctx, second, 5);
        static_cast<void>(close(ctx, std::move(second)));
        static_cast<void>(close(ctx, std::move(third)));
        CRUCIBLE_TEST_ASSERT(kTest, receive(ctx, consumer) == 5 && receive(ctx, consumer) == kEmpty);
        static_cast<void>(close(ctx, std::move(pool)));
        CRUCIBLE_TEST_ASSERT(kTest, receive(ctx, consumer) == kEnd);
        static_cast<void>(close(ctx, std::move(consumer)));
        std::move(producers).expect_empty("the channel has one first producer");
    };
    mint<Shape>(Shape::producer_count::template constant<1, 2>(), body);
}

template <class Shape>
void walk_an_empty_start() noexcept {
    auto body = [](auto&, auto consumer, auto producers, auto pool) noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        std::move(producers).expect_empty("the channel starts with no producer");
        CRUCIBLE_TEST_ASSERT(kTest, receive(ctx, consumer) == kEmpty);
        auto child = pool.split();
        // The count holds producers and no pool.
        CRUCIBLE_TEST_ASSERT(kTest, pool.count_live_producers(kNondet) == 0);
        static_cast<void>(close(ctx, std::move(pool)));
        CRUCIBLE_TEST_ASSERT(kTest, child.count_live_producers(kNondet) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, receive(ctx, consumer) == kEmpty);
        static_cast<void>(close(ctx, std::move(child)));
        CRUCIBLE_TEST_ASSERT(kTest, receive(ctx, consumer) == kEnd);
        static_cast<void>(close(ctx, std::move(consumer)));
    };
    mint<Shape>(Shape::producer_count::template constant<0, 1>(), body);
}

// The answer of a withdrawal that must give the proof, and of one that must give the pool back.
template <class Pool>
[[nodiscard]] auto expect_at_rest(Pool pool) noexcept {
    using AtRest = typename Pool::AtRest;
    return std::move(pool).withdraw().match(
        [](AtRest rest) noexcept { return rest; },
        [](Pool) noexcept -> AtRest { ::fixy::fatal("no producer and no other pool lives"); });
}
template <class Pool>
[[nodiscard]] Pool expect_pool_back(Pool pool) noexcept {
    using AtRest = typename Pool::AtRest;
    return std::move(pool).withdraw().match(
        [](AtRest) noexcept -> Pool { ::fixy::fatal("a producer or a second pool lives"); },
        [](Pool same) noexcept { return same; });
}

template <class Shape>
void walk_the_withdrawal() noexcept {
    using T = typename Shape::item_type;
    auto body = [](auto&, auto consumer, auto producers, auto minted_pool) noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        auto producer = producers.take_last().expect("the channel has one first producer");
        send<T>(ctx, producer, 7);
        auto pool = expect_pool_back(std::move(minted_pool));
        static_cast<void>(close(ctx, std::move(producer)));
        auto child = pool.split();
        auto same_pool = expect_pool_back(std::move(pool));
        static_cast<void>(close(ctx, std::move(child)));
        auto rest = expect_at_rest(std::move(same_pool));
        // Each push came before the proof, so Drained is final until the pool is back.
        CRUCIBLE_TEST_ASSERT(kTest, receive_at_rest(ctx, rest, consumer) == 7);
        CRUCIBLE_TEST_ASSERT(kTest, receive_at_rest(ctx, rest, consumer) == kEmpty);
        auto open_pool = std::move(rest).give_back();
        auto late = open_pool.open(kNondet).expect("the lane is free");
        send<T>(ctx, late, 8);
        static_cast<void>(close(ctx, std::move(late)));
        static_cast<void>(close(ctx, std::move(open_pool)));
        CRUCIBLE_TEST_ASSERT(kTest, receive(ctx, consumer) == 8 && receive(ctx, consumer) == kEnd);
        static_cast<void>(close(ctx, std::move(consumer)));
        std::move(producers).expect_empty("the channel has one first producer");
    };
    mint<Shape>(Shape::producer_count::template constant<1, 1>(), body);
}

// The proof stays right when the consumer closed first: only the pool is left.
template <class Shape>
void walk_the_withdrawal_after_the_consumer() noexcept {
    auto body = [](auto&, auto consumer, auto producers, auto minted_pool) noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        auto producer = producers.take_last().expect("the channel has one first producer");
        static_cast<void>(close(ctx, std::move(consumer)));
        auto pool = expect_pool_back(std::move(minted_pool));
        static_cast<void>(close(ctx, std::move(producer)));
        auto rest = expect_at_rest(std::move(pool));
        static_cast<void>(close(ctx, std::move(rest).give_back()));
        std::move(producers).expect_empty("the channel has one first producer");
    };
    mint<Shape>(Shape::producer_count::template constant<1, 1>(), body);
}

// A holder whose member returns early, so its pool is lost and no rule sees it.
template <class Pool>
struct ForgetfulHolder final {
    Pool pool;

    void finish(WorkerCtx const& ctx, bool is_early) && noexcept {
        if (is_early) return;
        static_cast<void>(close(ctx, std::move(pool)));
    }
};
template <class Shape>
void lose_the_pool() noexcept {
    auto body = [](auto&, auto consumer, auto producers, auto pool) noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        ForgetfulHolder holder{std::move(pool)};
        std::move(holder).finish(ctx, true);
        static_cast<void>(close(ctx, std::move(consumer)));
        std::move(producers).expect_empty("the channel starts with no producer");
    };
    mint<Shape>(Shape::producer_count::template constant<0, 1>(), body);
}

// The race: kThreads threads with a pool each, two lanes, and kJoins producers of kItemsEach items
// for each thread.  An item holds its thread, its producer and its place.
inline constexpr std::size_t kThreads = 4;
inline constexpr Item kJoins = 100;
inline constexpr Item kItemsEach = 20;
[[nodiscard]] inline Item number_at(::fixy::thread::BesideIndex thread, Item join, Item place) noexcept {
    return (Item{thread.raw()} * kJoins + join) * kItemsEach + place;
}

// Takes each number of the race one time, and those of one producer in their order.
class RaceCount final {
    static constexpr std::size_t kProducers = kThreads * std::size_t{kJoins};
    ::fixy::FixedArray<Item, kProducers> next_{};
    Item count_ = 0;

public:
    void take(Item number) noexcept {
        auto const producer =
            ::fixy::Index<kProducers>::check(number / kItemsEach).expect("an item names its producer");
        CRUCIBLE_TEST_ASSERT(kTest, number % kItemsEach == next_.at(producer));
        next_.set(producer, next_.at(producer) + 1);
        ++count_;
    }
    [[nodiscard]] Item count() const noexcept { return count_; }
};

template <class Shape>
void race_the_joins() noexcept {
    using T = typename Shape::item_type;
    WorkerCtx const ctx{eff::testing::bg()};
    auto const let_join = [](::fixy::thread::BesideIndex thread, auto pool, auto const& own_ctx) noexcept {
        for (Item join = 0; join < kJoins;) {
            CRUCIBLE_TEST_ASSERT(kTest, pool.count_live_producers(kNondet) <= 2);
            pool.open(kNondet).match(
                [&](auto producer) noexcept {
                    for (Item place = 0; place < kItemsEach; ++place)
                        send<T>(own_ctx, producer, number_at(thread, join, place));
                    static_cast<void>(close(own_ctx, std::move(producer)));
                    ++join;
                },
                []() noexcept { CRUCIBLE_SPIN_PAUSE; });
        }
        return close(own_ctx, std::move(pool));
    };
    auto body = [&ctx, &let_join](auto&, auto consumer, auto producers, auto pool) noexcept {
        std::move(producers).expect_empty("the channel starts with no producer");
        ::fixy::FixedList<std::remove_cvref_t<decltype(pool.split())>, kThreads> pools{};
        for (std::size_t thread = 0; thread < kThreads; ++thread)
            static_cast<void>(pools.append(pool.split()).expect("the list has a place for each thread"));
        static_cast<void>(close(ctx, std::move(pool)));
        auto drain = [&ctx, own = std::move(consumer)]() mutable noexcept {
            RaceCount count{};
            for (Item number = receive(ctx, own); number != kEnd; number = receive(ctx, own)) {
                if (number == kEmpty) {
                    CRUCIBLE_SPIN_PAUSE;
                } else {
                    count.take(number);
                }
            }
            static_cast<void>(close(ctx, std::move(own)));
            return count.count();
        };
        Item const count =
            ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(pools), let_join,
                                              std::move(drain))
                .match([](Item value) noexcept { return value; },
                       [](auto /*refusal*/) noexcept -> Item { ::fixy::fatal("the door starts each thread"); });
        CRUCIBLE_TEST_ASSERT(kTest, count == kThreads * kJoins * kItemsEach);
    };
    mint<Shape>(Shape::producer_count::template constant<0, 2>(), body);
}

template <class Shape>
void run_each_walk() noexcept {
    walk_the_lanes<Shape>();
    walk_an_empty_start<Shape>();
    walk_the_withdrawal<Shape>();
    walk_the_withdrawal_after_the_consumer<Shape>();
}

// The whole test of a shape of values and of the same shape of Boxes.
template <class Values, class Boxes>
void run_each_test() noexcept {
    // The child starts while the test has one thread.
    constexpr ::fixy::TextView kLost{"a pool of a merge channel ended with no close"};
    ::fixy::check::expect_dies(kTest, lose_the_pool<Values>, kLost);
    run_each_walk<Values>();
    run_each_walk<Boxes>();
    race_the_joins<Values>();
    race_the_joins<Boxes>();
}

}  // namespace late_join_rig
