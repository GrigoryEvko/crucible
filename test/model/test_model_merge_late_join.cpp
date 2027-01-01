// The pool of a merge channel (fixy/concurrent/ProducerPool.h) in each execution of some small
// programs, in the parked and in the plain shape.
//
//   the first part   Joins of values: two pools that close side by side, a lane that goes from a
//                    producer that closed to the next one, a producer that waits in the second lane,
//                    and a pool that nobody uses.
//   lanes            Two threads that claim and give back lanes side by side, and a plain channel whose
//                    consumer waits on an event count of the caller.
//   boxes            Boxes that stay in the lane when its next owner joins.
//   withdrawal       The withdrawal beside the last close of a producer.
//   no-join          A scope that ends as soon as each end closed, with no join of its threads.  The
//                    producer or the pool closes last, or the holder of the pool withdraws it.
//
// Each wait of the parked shape parks at once, so a notify that does not come leaves a thread
// asleep, and the search finds that.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <fixy/concurrent/ProducerPool.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using Item = std::uint32_t;
using Box = ::fixy::Box<Item>;
using cc::operator""_us;
using ParkAtOnce = cc::SpinFor<0_us>;
using WaitCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;
[[nodiscard]] WaitCtx context() noexcept { return WaitCtx{eff::testing::bg()}; }

template <class T, std::size_t Cells>
using ParkedShape = cc::Late<cc::ParkedMergeOf<T, cc::LaneCells{Cells}, cc::LaneCount{2}>>;
template <std::size_t Cells>
using PlainShapeOf = cc::Late<cc::MergeOf<Item, cc::LaneCells{Cells}, cc::LaneCount{2}>>;
using PlainShape = PlainShapeOf<1>;

template <class T>
[[nodiscard]] T item_of(Item number) noexcept {
    if constexpr (cc::ChannelBox<T>) {
        return ::fixy::mint_box<Item>(eff::testing::test().alloc, number);
    } else {
        return number;
    }
}
[[nodiscard]] Item number_of(Item number) noexcept { return number; }
[[nodiscard]] Item number_of(Box const& box) noexcept { return *box; }

// A set of the numbers of items, each one below 32.
[[nodiscard]] constexpr Item bit_of(Item number) noexcept { return Item{1} << number; }

// Runs body with a channel of a late shape.  rest gets the numbers of the Boxes that are left.
template <class Shape, std::int64_t First, std::int64_t Lanes, class Body>
void with_late_merge(model::Run run, Item& rest, Body&& body) noexcept {
    auto on_rest = [&rest](Box box) noexcept { rest |= bit_of(number_of(box)); };
    auto const at_end = [run, &on_rest](auto& channel, auto const& key) noexcept {
        run.require(channel.has_each_side_ended(), "the mint found a side that did not end");
        if constexpr (cc::ChannelBox<typename Shape::item_type>) channel.give_rest(key, kNondet, on_rest);
    };
    auto const count = Shape::producer_count::template constant<First, Lanes>();
    model::with_channel<Shape>(typename Shape::lanes_of_mint{eff::testing::test().alloc, count},
                               static_cast<Body&&>(body), at_end);
}

// Sends one item, and gives true when the lane took it.
template <class T, class Producer>
[[nodiscard]] bool send(Producer& producer, WaitCtx const& ctx, Item number) noexcept {
    return producer.template send_waiting<ParkAtOnce>(ctx, item_of<T>(number))
        .match([](cc::ItemTaken) noexcept { return true; },
               [](auto refusal) noexcept {
                   if constexpr (cc::ChannelBox<T>) static_cast<void>(std::move(refusal).take_item());
                   return false;
               });
}

// Opens a producer when a lane is free.
template <class Pool>
[[nodiscard]] typename Pool::Producer open_when_a_lane_is_free(Pool& pool) noexcept {
    for (;;) {
        ::fixy::Option<typename Pool::Producer> producer = pool.open(kNondet);
        if (producer.is_some()) return std::move(producer).expect("the test above found a producer");
        std::move(producer).expect_none("the test above found no producer");
        CRUCIBLE_SPIN_PAUSE;
    }
}

// Receives up to most items or to the end of the stream, and closes.  Gives the numbers in the order
// of the receives, as the digits of one number.
constexpr Item kToTheEnd = 9;
template <class T, class Consumer>
[[nodiscard]] Item receive_and_close(Consumer consumer, Item most) noexcept {
    WaitCtx const ctx = context();
    Item seen = 0;
    bool has_ended = false;
    for (Item count = 0; count != most && !has_ended; ++count)
        consumer.template receive_waiting<ParkAtOnce>(ctx).match(
            [&seen](T item) noexcept { seen = seen * 10 + number_of(item); },
            [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    static_cast<void>(std::move(consumer).close(ctx));
    return seen;
}

// A pool splits while it lives, and both pools close side by side.  Each one lets a producer join
// that sends Items items.
template <Item Items>
void run_two_pools(model::Run run) noexcept {
    Item rest = 0;
    Item seen = 0;
    with_late_merge<ParkedShape<Item, 1>, 0, 2>(
        run, rest, [run, &seen](auto&, auto consumer, auto producers, auto pool) noexcept {
            std::move(producers).expect_empty("the channel starts with no producer");
            auto const join_and_close = [run](auto own, Item number) noexcept {
                WaitCtx const ctx = context();
                auto producer = own.open(kNondet).expect("each pool has a lane");
                if (Items != 0) run.require(send<Item>(producer, ctx, number), "the consumer receives to the end");
                static_cast<void>(std::move(producer).close(ctx));
                static_cast<void>(std::move(own).close(ctx));
            };
            auto child = pool.split();
            model::run_owning_threads(
                run, [&, own = std::move(pool)]() mutable noexcept { join_and_close(std::move(own), 1); },
                [&, own = std::move(child)]() mutable noexcept { join_and_close(std::move(own), 2); },
                [&seen, own = std::move(consumer)]() mutable noexcept {
                    seen = receive_and_close<Item>(std::move(own), kToTheEnd);
                });
        });
    run.require(Items == 0 ? seen == 0 : seen == 12 || seen == 21, "an item is lost");
}

// The one lane goes from a producer that closed to the producer that joins.  The pool closes
// directly after the join.
template <class T>
void run_a_join_into_a_used_lane(model::Run run) noexcept {
    Item rest = 0;
    Item seen = 0;
    with_late_merge<ParkedShape<T, 1>, 1, 1>(
        run, rest, [run, &seen](auto&, auto consumer, auto producers, auto pool) noexcept {
            auto first = producers.take_last().expect("the channel has one first producer");
            model::run_owning_threads(
                run,
                [run, own = std::move(first)]() mutable noexcept {
                    WaitCtx const ctx = context();
                    run.require(send<T>(own, ctx, 1), "the consumer receives to the end");
                    static_cast<void>(std::move(own).close(ctx));
                },
                [run, own = std::move(pool)]() mutable noexcept {
                    WaitCtx const ctx = context();
                    auto joined = open_when_a_lane_is_free(own);
                    static_cast<void>(std::move(own).close(ctx));
                    run.require(send<T>(joined, ctx, 2), "the consumer receives to the end");
                    static_cast<void>(std::move(joined).close(ctx));
                },
                [&seen, own = std::move(consumer)]() mutable noexcept {
                    seen = receive_and_close<T>(std::move(own), kToTheEnd);
                });
            std::move(producers).expect_empty("the channel has one first producer");
        });
    run.require(seen == 12 && rest == 0, "an item is lost, or the lane changed its order");
}

// A producer joins into the second lane and waits there for room, while the first lane stays empty.
void run_a_wait_in_the_second_lane(model::Run run) noexcept {
    Item rest = 0;
    Item seen = 0;
    with_late_merge<ParkedShape<Item, 1>, 1, 2>(
        run, rest, [run, &seen](auto&, auto consumer, auto producers, auto pool) noexcept {
            auto first = producers.take_last().expect("the channel has one first producer");
            model::run_owning_threads(
                run,
                [run, own = std::move(first), own_pool = std::move(pool)]() mutable noexcept {
                    WaitCtx const ctx = context();
                    auto joined = own_pool.open(kNondet).expect("the second lane is free");
                    for (Item number = 1; number <= 2; ++number)
                        run.require(send<Item>(joined, ctx, number), "the consumer receives to the end");
                    static_cast<void>(std::move(joined).close(ctx));
                    static_cast<void>(std::move(own).close(ctx));
                    static_cast<void>(std::move(own_pool).close(ctx));
                },
                [&seen, own = std::move(consumer)]() mutable noexcept {
                    seen = receive_and_close<Item>(std::move(own), kToTheEnd);
                });
            std::move(producers).expect_empty("the channel has one first producer");
        });
    run.require(seen == 12, "an item is lost, or the lane changed its order");
}

// Nobody uses the pool, and its close can be the last one beside a consumer that parks.
void run_an_unused_pool(model::Run run) noexcept {
    Item rest = 0;
    Item seen = 0;
    with_late_merge<ParkedShape<Item, 1>, 1, 1>(
        run, rest, [run, &seen](auto&, auto consumer, auto producers, auto pool) noexcept {
            auto first = producers.take_last().expect("the channel has one first producer");
            model::run_owning_threads(
                run,
                [run, own = std::move(first)]() mutable noexcept {
                    WaitCtx const ctx = context();
                    run.require(send<Item>(own, ctx, 1), "the consumer receives to the end");
                    static_cast<void>(std::move(own).close(ctx));
                },
                [own = std::move(pool)]() mutable noexcept { static_cast<void>(std::move(own).close(context())); },
                [&seen, own = std::move(consumer)]() mutable noexcept {
                    seen = receive_and_close<Item>(std::move(own), kToTheEnd);
                });
            std::move(producers).expect_empty("the channel has one first producer");
        });
    run.require(seen == 1, "an item is lost");
}

// Receives each item that the lanes of a plain channel hold after each producer and each pool closed,
// and closes.  Gives the numbers as the digits of one number.
template <class Consumer>
[[nodiscard]] Item drain_and_close(model::Run run, Consumer consumer) noexcept {
    Item seen = 0;
    for (bool has_ended = false; !has_ended;)
        consumer.try_receive(kNondet).match(
            [&seen](Item number) noexcept { seen = seen * 10 + number; },
            [run](cc::RingEmpty) noexcept { run.require(false, "each producer closed, and the stream did not end"); },
            [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    static_cast<void>(std::move(consumer).close());
    return seen;
}

// Two pools of a plain channel let a producer join each, side by side.  A lane that both claim loses
// an item.
void run_two_claims_side_by_side(model::Run run) noexcept {
    Item rest = 0;
    with_late_merge<PlainShapeOf<4>, 0, 2>(run, rest, [run](auto&, auto consumer, auto producers, auto pool) noexcept {
        std::move(producers).expect_empty("the channel starts with no producer");
        auto const join_and_close = [run](auto own, Item number) noexcept {
            auto producer = own.open(kNondet).expect("each pool has a lane");
            run.require(producer.try_push(number), "four cells have room");
            static_cast<void>(std::move(producer).close());
            static_cast<void>(std::move(own).close());
        };
        auto child = pool.split();
        model::run_owning_threads(
            run, [&, own = std::move(pool)]() mutable noexcept { join_and_close(std::move(own), 1); },
            [&, own = std::move(child)]() mutable noexcept { join_and_close(std::move(own), 2); });
        Item const seen = drain_and_close(run, std::move(consumer));
        run.require(seen == 12 || seen == 21, "an item is lost");
    });
}

// The one lane of a plain channel goes from a producer that closes to the next one.  Only the set of
// the lanes orders the two, so a lane that goes back with no release order is a data race.
void run_a_claim_beside_a_close(model::Run run) noexcept {
    Item rest = 0;
    with_late_merge<PlainShapeOf<4>, 1, 1>(run, rest, [run](auto&, auto consumer, auto producers, auto pool) noexcept {
        auto first = producers.take_last().expect("the channel has one first producer");
        model::run_owning_threads(
            run,
            [run, own = std::move(first)]() mutable noexcept {
                run.require(own.try_push(1), "four cells have room");
                static_cast<void>(std::move(own).close());
            },
            [run, own = std::move(pool)]() mutable noexcept {
                own.open(kNondet).match(
                    [run](auto joined) noexcept {
                        run.require(joined.try_push(2), "four cells have room");
                        static_cast<void>(std::move(joined).close());
                    },
                    []() noexcept {});
                static_cast<void>(std::move(own).close());
            });
        std::move(producers).expect_empty("the channel has one first producer");
        Item const seen = drain_and_close(run, std::move(consumer));
        run.require(seen == 1 || seen == 12, "an item is lost, or the lane changed its order");
    });
}

// Each of two threads closes a first producer and lets a next one join.  After the threads, each lane
// must be free again.
void run_two_changes_side_by_side(model::Run run) noexcept {
    Item rest = 0;
    with_late_merge<ParkedShape<Item, 4>, 2, 2>(
        run, rest, [run](auto&, auto consumer, auto producers, auto pool) noexcept {
            static_cast<void>(std::move(consumer).close(context()));
            auto second = producers.take_last().expect("the channel has two first producers");
            auto first = producers.take_last().expect("the channel has two first producers");
            auto const change = [run](auto old, auto own) noexcept {
                WaitCtx const ctx = context();
                static_cast<void>(std::move(old).close(ctx));
                auto joined = own.open(kNondet).expect("two producers live at most, so a lane is free");
                run.require(joined.try_push(ctx, 1), "four cells have room");
                static_cast<void>(std::move(joined).close(ctx));
                static_cast<void>(std::move(own).close(ctx));
            };
            auto left = pool.split();
            auto right = pool.split();
            model::run_owning_threads(
                run,
                [&, own = std::move(first), own_pool = std::move(left)]() mutable noexcept {
                    change(std::move(own), std::move(own_pool));
                },
                [&, own = std::move(second), own_pool = std::move(right)]() mutable noexcept {
                    change(std::move(own), std::move(own_pool));
                });
            std::move(producers).expect_empty("the channel has two first producers");
            auto one = pool.open(kNondet).expect("the first lane came back");
            auto other = pool.open(kNondet).expect("the second lane came back");
            static_cast<void>(std::move(one).close(context()));
            static_cast<void>(std::move(other).close(context()));
            static_cast<void>(std::move(pool).close(context()));
        });
}

// The consumer of a plain channel waits on an event count of the caller.  The pool closes last.  When
// its holder does not notify after that close, the consumer waits for ever.
template <bool IsPoolNotified>
void run_an_event_count_of_the_caller(model::Run run) noexcept {
    Item rest = 0;
    cc::EventCount events{};
    with_late_merge<PlainShapeOf<4>, 1, 1>(
        run, rest, [run, &events](auto&, auto consumer, auto producers, auto pool) noexcept {
            auto first = producers.take_last().expect("the channel has one first producer");
            model::run_owning_threads(
                run,
                [run, &events, own = std::move(first), own_pool = std::move(pool)]() mutable noexcept {
                    WaitCtx const ctx = context();
                    run.require(own.try_push(1), "four cells have room");
                    events.notify_one(ctx);
                    static_cast<void>(std::move(own).close());
                    events.notify_one(ctx);
                    static_cast<void>(std::move(own_pool).close());
                    if constexpr (IsPoolNotified) events.notify_one(ctx);
                },
                [&events, own = std::move(consumer)]() mutable noexcept {
                    WaitCtx const ctx = context();
                    for (bool has_ended = false; !has_ended;)
                        own.template receive_waiting<ParkAtOnce>(ctx, events, kNondet)
                            .match([](Item) noexcept {}, [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
                    static_cast<void>(std::move(own).close());
                });
            std::move(producers).expect_empty("the channel has one first producer");
        });
}

// Boxes stay in the lane when its next owner joins, and the consumer closes after Received of them.
// Each Box goes to one place.
template <Item Received>
void run_boxes_that_stay(model::Run run) noexcept {
    Item rest = 0;
    Item seen = 0;
    Item taken_first = 0;
    Item taken_next = 0;
    with_late_merge<ParkedShape<Box, 2>, 1, 1>(
        run, rest, [&, run](auto&, auto consumer, auto producers, auto pool) noexcept {
            auto first = producers.take_last().expect("the channel has one first producer");
            model::run_owning_threads(
                run,
                [&taken_first, own = std::move(first)]() mutable noexcept {
                    WaitCtx const ctx = context();
                    if (send<Box>(own, ctx, 1)) taken_first = bit_of(1);
                    static_cast<void>(std::move(own).close(ctx));
                },
                [&taken_next, own = std::move(pool)]() mutable noexcept {
                    WaitCtx const ctx = context();
                    auto joined = open_when_a_lane_is_free(own);
                    for (Item number = 2; number <= 3; ++number)
                        if (send<Box>(joined, ctx, number)) taken_next |= bit_of(number);
                    static_cast<void>(std::move(joined).close(ctx));
                    static_cast<void>(std::move(own).close(ctx));
                },
                [&seen, own = std::move(consumer)]() mutable noexcept {
                    seen = receive_and_close<Box>(std::move(own), Received);
                });
            std::move(producers).expect_empty("the channel has one first producer");
        });
    Item got = 0;
    for (Item left = seen; left != 0; left /= 10)
        got |= bit_of(left % 10);
    run.require((got & rest) == 0, "one Box went to two places");
    run.require((got | rest) == (taken_first | taken_next), "a Box that the lane took went nowhere");
}

// The consumer is gone, and the holder of the one pool asks beside the last close of a producer.
// With the proof, the holder closes, and then each end must have closed.
void run_a_withdrawal_after_the_consumer(model::Run run) noexcept {
    Item rest = 0;
    with_late_merge<ParkedShape<Item, 1>, 1, 1>(
        run, rest, [run](auto& channel, auto consumer, auto producers, auto pool) noexcept {
            auto first = producers.take_last().expect("the channel has one first producer");
            static_cast<void>(std::move(consumer).close(context()));
            model::run_owning_threads(
                run,
                [own = std::move(first)]() mutable noexcept { static_cast<void>(std::move(own).close(context())); },
                [run, &channel, own = std::move(pool)]() mutable noexcept {
                    using Pool = decltype(own);
                    std::move(own).withdraw().match(
                        [run, &channel](typename Pool::AtRest at_rest) noexcept {
                            static_cast<void>(std::move(at_rest).give_back().close(context()));
                            run.require(channel.has_each_side_ended(), "the proof came before the last close");
                        },
                        [](Pool same) noexcept { static_cast<void>(std::move(same).close(context())); });
                });
            std::move(producers).expect_empty("the channel has one first producer");
        });
}

// One thread owns the consumer and the pool.  The proof gives each item that is left before it says
// Drained.
template <class Shape>
void run_a_withdrawal_before_the_last_receive(model::Run run) noexcept {
    constexpr bool wakes = Shape::template channel<model::ModelBrand>::wakes_its_waiters;
    Item rest = 0;
    with_late_merge<Shape, 1, 1>(run, rest, [run](auto&, auto consumer, auto producers, auto pool) noexcept {
        auto const close = [](auto end) noexcept {
            if constexpr (wakes) {
                static_cast<void>(std::move(end).close(context()));
            } else {
                static_cast<void>(std::move(end).close());
            }
        };
        auto const receive = [](auto& at_rest, auto& own) noexcept {
            if constexpr (wakes) {
                return at_rest.receive(own, context());
            } else {
                return at_rest.receive(own, kNondet);
            }
        };
        auto first = producers.take_last().expect("the channel has one first producer");
        model::run_owning_threads(
            run,
            [run, &close, own = std::move(first)]() mutable noexcept {
                if constexpr (wakes) {
                    run.require(own.try_push(context(), 1), "an empty lane has room");
                } else {
                    run.require(own.try_push(1), "an empty lane has room");
                }
                close(std::move(own));
            },
            [run, &close, &receive, own = std::move(consumer), own_pool = std::move(pool)]() mutable noexcept {
                using Pool = decltype(own_pool);
                using Proof = ::fixy::Option<typename Pool::AtRest>;
                Proof proof = std::move(own_pool).withdraw().match(
                    [](typename Pool::AtRest at_rest) noexcept { return Proof::some(std::move(at_rest)); },
                    [&close](Pool same) noexcept {
                        close(std::move(same));
                        return Proof{::fixy::none};
                    });
                if (proof.is_some()) {
                    auto at_rest = std::move(proof).expect("the test above found the proof");
                    Item count = 0;
                    for (bool is_drained = false; !is_drained;)
                        receive(at_rest, own)
                            .match([&count](Item) noexcept { ++count; },
                                   [&is_drained](cc::Drained) noexcept { is_drained = true; });
                    run.require(count == 1, "the proof said Drained before the last item came");
                    close(std::move(at_rest).give_back());
                } else {
                    std::move(proof).expect_none("the test above found no proof");
                }
                close(std::move(own));
            });
        std::move(producers).expect_empty("the channel has one first producer");
    });
}

// Holds an end for a different thread.  The caller orders the two calls.
template <class End>
class[[= ::foundation::linear::scope_end_door{}]] HandOver final {
    ::fixy::Option<End> end_{::fixy::none};

public:
    HandOver() noexcept = default;
    HandOver(HandOver const&) = delete("two threads share one place");
    HandOver& operator=(HandOver const&) = delete("two threads share one place");
    ~HandOver() { std::move(end_).expect_none("the other thread took the end"); }
    void give(End end) noexcept { end_.fill(std::move(end)); }
    [[nodiscard]] End take() noexcept { return end_.take().expect("the mint gave the end"); }
};
template <class Shape>
struct LooseEnds final {
    using Channel = typename Shape::template channel<model::ModelBrand>;
    HandOver<typename Channel::PoolEnd> pool{};
    HandOver<typename Channel::ConsumerEnd> receiver{};
    HandOver<typename Channel::ProducerEnd> producer{};
    ::fixy::Atomic<Item> is_open{0};

    void wait() const noexcept {
        while (is_open.load_acquire() == 0)
            CRUCIBLE_SPIN_PAUSE;
    }
};

// Gives the ends away and waits only until each of them counted itself out.  With a first producer,
// the consumer closes here before the other threads start.
template <class Shape, std::int64_t First>
[[gnu::noinline]] void open_with_no_join(model::Run run, LooseEnds<Shape>& loose) noexcept {
    Item rest = 0;
    with_late_merge<Shape, First, 1>(
        run, rest, [&loose](auto& channel, auto consumer, auto producers, auto pool) noexcept {
            loose.pool.give(std::move(pool));
            if constexpr (First == 0) {
                loose.receiver.give(std::move(consumer));
            } else {
                loose.producer.give(producers.take_last().expect("the channel has one first producer"));
                static_cast<void>(std::move(consumer).close(context()));
            }
            std::move(producers).expect_empty("the first producer has a thread");
            loose.is_open.store_release(1);
            while (!channel.has_each_side_ended())
                CRUCIBLE_SPIN_PAUSE;
        });
}

// Writes over the frames that ended, as each later call does.
[[gnu::noinline]] Item write_over_ended_frames(Item start) noexcept {
    ::fixy::FixedArray<Item, 2048> words{};
    Item word = start;
    for (::fixy::Index<2048> const place : words.indices())
        words.set(place, word++);
    return words.at(::fixy::index<7>());
}

// A producer joins and closes, and no join comes before the end of the channel, which stands in a
// frame of the first thread.  So a touch of the channel after the last step of a close is a data race.
// The last close of the stream is that of the producer or that of the pool.
template <bool IsProducerLast>
void run_with_no_join(model::Run run) noexcept {
    LooseEnds<ParkedShape<Item, 1>> loose{};
    run.threads(
        [&]() noexcept {
            open_with_no_join<ParkedShape<Item, 1>, 0>(run, loose);
            run.require(write_over_ended_frames(1) == 8, "the frame holds its own words");
        },
        [&]() noexcept {
            loose.wait();
            auto pool = loose.pool.take();
            auto producer = pool.open(kNondet).expect("the lane is free");
            if constexpr (IsProducerLast) {
                static_cast<void>(std::move(pool).close(context()));
                static_cast<void>(std::move(producer).close(context()));
            } else {
                static_cast<void>(std::move(producer).close(context()));
                static_cast<void>(std::move(pool).close(context()));
            }
        },
        [&]() noexcept {
            loose.wait();
            run.require(receive_and_close<Item>(loose.receiver.take(), kToTheEnd) == 0, "nobody sent an item");
        });
}
// The holder of the pool gets the proof and closes, so the channel ends beside a producer that did
// its last step.  Without the proof, the channel can wait for that producer.
void run_a_withdrawal_with_no_join(model::Run run) noexcept {
    LooseEnds<ParkedShape<Item, 1>> loose{};
    run.threads(
        [&]() noexcept {
            open_with_no_join<ParkedShape<Item, 1>, 1>(run, loose);
            run.require(write_over_ended_frames(1) == 8, "the frame holds its own words");
        },
        [&]() noexcept {
            loose.wait();
            static_cast<void>(loose.producer.take().close(context()));
        },
        [&]() noexcept {
            loose.wait();
            auto pool = loose.pool.take();
            using Pool = decltype(pool);
            std::move(pool).withdraw().match(
                [](typename Pool::AtRest at_rest) noexcept {
                    static_cast<void>(std::move(at_rest).give_back().close(context()));
                },
                [](Pool same) noexcept { static_cast<void>(std::move(same).close(context())); });
        });
}
// The same in the plain shape, where the pool closes before the producer that it opened.
void run_the_plain_shape_with_no_join(model::Run run) noexcept {
    LooseEnds<PlainShape> loose{};
    run.threads(
        [&]() noexcept {
            open_with_no_join<PlainShape, 0>(run, loose);
            run.require(write_over_ended_frames(1) == 8, "the frame holds its own words");
        },
        [&]() noexcept {
            loose.wait();
            auto pool = loose.pool.take();
            auto producer = pool.open(kNondet).expect("the lane is free");
            static_cast<void>(std::move(pool).close());
            run.require(producer.try_push(1), "an empty lane has room");
            static_cast<void>(std::move(producer).close());
        },
        [&]() noexcept {
            loose.wait();
            auto consumer = loose.receiver.take();
            Item count = 0;
            for (bool has_ended = false; !has_ended;)
                consumer.try_receive(kNondet).match([&count](Item) noexcept { ++count; },
                                                    [](cc::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                                                    [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
            run.require(count == 1, "an item is lost");
            static_cast<void>(std::move(consumer).close());
        });
}

}  // namespace

int main() {
    if (model::is_part_run("boxes")) {
        model::expect_success("Boxes that stay beside a join, one received", run_boxes_that_stay<1>,
                              {.preemptions = 1});
        model::expect_success("Boxes that stay beside a join, none received", run_boxes_that_stay<0>);
        model::expect_success("Boxes through a lane that changes its owner", run_a_join_into_a_used_lane<Box>,
                              {.preemptions = 1});
        return 0;
    }
    if (model::is_part_run("withdrawal")) {
        model::expect_success("a withdrawal after the close of the consumer", run_a_withdrawal_after_the_consumer);
        model::expect_success("a withdrawal before the last receive",
                              run_a_withdrawal_before_the_last_receive<ParkedShape<Item, 1>>);
        model::expect_success("a withdrawal before the last receive, plain",
                              run_a_withdrawal_before_the_last_receive<PlainShape>);
        return 0;
    }
    if (model::is_part_run("no-join")) {
        model::expect_success("a channel that ends with the pool, with no join", run_with_no_join<false>);
        model::expect_success("a channel that ends with the producer, with no join", run_with_no_join<true>);
        model::expect_success("a withdrawal with no join", run_a_withdrawal_with_no_join);
        model::expect_success("a plain channel that ends with no join", run_the_plain_shape_with_no_join);
        return 0;
    }
    if (model::is_part_run("lanes")) {
        model::expect_success("two claims side by side", run_two_claims_side_by_side);
        model::expect_success("a claim beside a close", run_a_claim_beside_a_close);
        model::expect_success("two changes of a lane side by side", run_two_changes_side_by_side, {.preemptions = 1});
        model::expect_success("a pool that notifies the event count of the caller",
                              run_an_event_count_of_the_caller<true>);
        model::expect_failure("a pool that does not notify the event count of the caller", "no thread can take a step",
                              run_an_event_count_of_the_caller<false>);
        return 0;
    }
    if (model::is_part_run("two_pools")) {
        model::expect_success("two pools with a join each", run_two_pools<0>, {.preemptions = 1});
        model::expect_success("two pools with a join and an item each", run_two_pools<1>, {.preemptions = 0});
        return 0;
    }
    model::expect_success("a lane that changes its owner", run_a_join_into_a_used_lane<Item>, {.preemptions = 1});
    model::expect_success("a producer that waits in the second lane", run_a_wait_in_the_second_lane,
                          {.preemptions = 1});
    model::expect_success("a pool that nobody uses", run_an_unused_pool, {.preemptions = 1});
    return 0;
}
