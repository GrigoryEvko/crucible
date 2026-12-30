// Tests of the merge channel of fixy/concurrent/MergeChannel.h.
//
//   walk_the_end      The order of the steps is fixed.  The first producer ends before
//                     the second one pushes, and the consumer still gets the item of
//                     the second.  The second producer goes to a next holder.
//   hand_the_consumer_on  The consumer moves to a second thread after each count of
//                     receives.  The next holder goes on at the next item.
//   walk_the_batches  The batch push and the batch receive, with a full lane.
//   walk_each_lane    One item in either of two lanes, with the cursor at either lane.
//   walk_the_sends    A send into a lane with room, into a full lane, and after the close of
//                     the consumer, alone and in a batch.
//   lend_the_ends     A wait borrows each end, as the object of wait_for and of push_waiting, and
//                     from a closure that holds a Ref of the end.
//   lose_an_end       A producer or the consumer ends with no close, and the mint ends the
//                     process.
//   race_the_end      Each producer is on a thread of its own and closes directly
//                     after its last push.  The consumer receives from the start, so
//                     its empty walks meet the last pushes and the ends.  It must get
//                     each item, in the order of its producer, before StreamEnded.
//                     The race runs with 2 to 64 producers and with each form of the
//                     receive.  The tsan preset runs the same binary.
//   race_the_close    The consumer closes after some items, and each producer sends until
//                     it learns that.  With a push in place of the send, no producer ends.
//
// A lane of the race holds fewer items than its producer pushes, so a producer also
// waits for room.  The check file of the header drives the receive with a script of the
// schedule, so a receive with no second walk is red there with no luck.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

// The codes of an answer with no item.  No test pushes an item with such a number.
constexpr Item kEmpty = ~Item{0};
constexpr Item kEnded = ~Item{1};

// The item of an answer, or the code of the case.
[[nodiscard]] Item code_of(c::Received<Item> got) noexcept {
    return std::move(got).match([](Item item) noexcept { return item; }, [](c::RingEmpty) noexcept { return kEmpty; },
                                [](c::StreamEnded) noexcept { return kEnded; });
}

void walk_the_end() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{8}>;
    static_assert(Shape::producer_count::check(0).is_none() && Shape::producer_count::check(9).is_none());
    bool const is_walked = c::mint_merge<Shape>(
        eff::testing::test().alloc, Shape::producer_count::check(2).expect("two producers fit the shape"),
        [](auto& channel, auto consumer, auto producers) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, producers.size() == 2);
            auto second = producers.take_last().expect("the list holds two producers");
            auto first = producers.take_last().expect("the list holds two producers");

            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == kEmpty);
            CRUCIBLE_TEST_ASSERT(kTest, first.try_push(1));
            static_cast<void>(std::move(first).close());
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 1);
            // The second producer did not end, so the empty ring is no end of the stream.
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == kEmpty && !channel.has_ended());

            for (Item item = 2; item <= 5; ++item)
                CRUCIBLE_TEST_ASSERT(kTest, second.try_push(item));
            CRUCIBLE_TEST_ASSERT(kTest, !second.try_push(6));
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 2);
            // The next holder of the producer is a thread, and it goes on in the same lane.
            ::slot_rig::run_two_sides(
                WorkerCtx{eff::testing::bg()},
                [holder = std::move(second)](auto const&) mutable noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, holder.try_push(6));
                    static_cast<void>(std::move(holder).close());
                },
                []() noexcept {});
            CRUCIBLE_TEST_ASSERT(kTest, channel.has_ended());
            for (Item item = 3; item <= 6; ++item)
                CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == item);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == kEnded);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == kEnded);
            static_cast<void>(std::move(consumer).close());
            std::move(producers).expect_empty("the list held two producers");
            return true;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_walked);
}

// The consumer moves to a second thread in the middle of a walk, while its lane can hold pops that
// it did not publish.  The next holder goes on after them.  Its walk that finds no item publishes
// them with its own pops, so the producer then finds each cell free.
void hand_the_consumer_on() noexcept {
    constexpr std::uint32_t cells = 16;
    // A pop publishes the tail one time for four pops, so the last two of these leave it behind.
    constexpr Item pushed = 14;
    using Shape = c::MergeOf<Item, c::LaneCells{cells}, c::LaneCount{2}>;
    for (Item taken = 0; taken <= pushed; ++taken) {
        static_cast<void>(c::mint_merge<Shape>(
            eff::testing::test().alloc, Shape::producer_count::constant<2>(),
            [taken](auto&, auto consumer, auto producers) noexcept {
                auto second = producers.take_last().expect("the list holds two producers");
                auto first = producers.take_last().expect("the list holds two producers");
                for (Item item = 0; item < pushed; ++item)
                    CRUCIBLE_TEST_ASSERT(kTest, first.try_push(item));
                for (Item item = 0; item < taken; ++item)
                    CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == item);
                ::slot_rig::run_two_sides(
                    WorkerCtx{eff::testing::bg()},
                    [taken, holder = std::move(consumer)](auto const&) mutable noexcept {
                        for (Item item = taken; item < pushed; ++item)
                            CRUCIBLE_TEST_ASSERT(kTest, code_of(holder.try_receive(kNondet)) == item);
                        CRUCIBLE_TEST_ASSERT(kTest, code_of(holder.try_receive(kNondet)) == kEmpty);
                        static_cast<void>(std::move(holder).close());
                    },
                    []() noexcept {});
                for (Item item = 0; item < cells; ++item)
                    CRUCIBLE_TEST_ASSERT(kTest, first.try_push(item));
                static_cast<void>(std::move(first).close());
                static_cast<void>(std::move(second).close());
                std::move(producers).expect_empty("the list held two producers");
            }));
    }
}

void walk_the_batches() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{16}, c::LaneCount{1}>;
    static_cast<void>(c::mint_merge<Shape>(
        eff::testing::test().alloc, Shape::producer_count::check(1).expect("one producer fits the shape"),
        [](auto&, auto consumer, auto producers) noexcept {
            auto producer = producers.take_last().expect("the list holds one producer");
            ::fixy::FixedArray<Item, 20> items{};
            for (::fixy::Index<20> const index : items.indices())
                items.set(index, index.raw() + 1);
            ::fixy::View<Item const> rest{items.view()};
            CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest) == 16 && rest.size() == 4);
            CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest) == 0 && rest.size() == 4);

            Item next = 1;
            bool is_in_order = true;
            auto const take = [&next, &is_in_order](::fixy::View<Item const> run) noexcept {
                for (Item const item : run) {
                    is_in_order = is_in_order && item == next;
                    ++next;
                }
            };
            // The code of a batch is its count, or the case.
            while (code_of(consumer.try_receive_batch(kNondet, take)) != kEmpty) {}
            CRUCIBLE_TEST_ASSERT(kTest, next == 17 && is_in_order);
            CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest) == 4 && rest.size() == 0);
            static_cast<void>(std::move(producer).close());
            while (code_of(consumer.try_receive_batch(kNondet, take)) != kEnded) {}
            CRUCIBLE_TEST_ASSERT(kTest, next == 21 && is_in_order);
            static_cast<void>(std::move(consumer).close());
            std::move(producers).expect_empty("the list held one producer");
        }));
}

// The one item of the channel is in the lane of one of two producers, and the cursor of the
// consumer is at either lane.  The next receive must find the item in one call, so each walk
// reads each lane.
void walk_each_lane() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{2}>;
    bool const is_walked = c::mint_merge<Shape>(
        eff::testing::test().alloc, Shape::producer_count::check(2).expect("two producers fit the shape"),
        [](auto&, auto consumer, auto producers) noexcept {
            auto second = producers.take_last().expect("the list holds two producers");
            auto first = producers.take_last().expect("the list holds two producers");
            auto const nothing = [](::fixy::View<Item const>) noexcept {};
            // An empty walk of two lanes leaves the cursor where it was, and an item leaves
            // it at the lane of the item.  So the eight turns meet each pair of the two lanes.
            for (Item const is_first : ::fixy::FixedArray<Item, 8>{1U, 1U, 0U, 0U, 1U, 0U, 1U, 0U}) {
                CRUCIBLE_TEST_ASSERT(kTest, is_first != 0 ? first.try_push(7) : second.try_push(7));
                CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive_batch(kNondet, nothing)) == 1);
                CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive_batch(kNondet, nothing)) == kEmpty);
                CRUCIBLE_TEST_ASSERT(kTest, is_first != 0 ? first.try_push(8) : second.try_push(8));
                CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 8);
            }
            static_cast<void>(std::move(first).close());
            static_cast<void>(std::move(second).close());
            static_cast<void>(std::move(consumer).close());
            std::move(producers).expect_empty("the list held two producers");
            return true;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_walked);
}

// The count of the items that a send gave to the lane, or the code of the case.
constexpr Item kFull = ~Item{2};
constexpr Item kGone = ~Item{3};
template <class Taken>
[[nodiscard]] Item code_of(c::Sent<Taken> sent) noexcept {
    return std::move(sent).match(
        [](Taken taken) noexcept -> Item {
            if constexpr (std::is_same_v<Taken, c::ItemTaken>) {
                static_cast<void>(taken);
                return 1;
            } else {
                return taken;
            }
        },
        [](c::LaneFull) noexcept { return kFull; }, [](c::ConsumerGone) noexcept { return kGone; });
}

// The consumer closes with room for one item in the first lane and with an empty second
// lane.  The lanes still take the items that they have room for, and nobody receives them.
void walk_the_sends() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{2}>;
    bool const is_walked = c::mint_merge<Shape>(
        eff::testing::test().alloc, Shape::producer_count::check(2).expect("two producers fit the shape"),
        [](auto& channel, auto consumer, auto producers) noexcept {
            auto second = producers.take_last().expect("the list holds two producers");
            auto first = producers.take_last().expect("the list holds two producers");
            for (Item item = 1; item <= 4; ++item)
                CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_send(item)) == 1);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_send(5)) == kFull && !channel.has_consumer_ended());
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 1);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_send(5)) == 1 && code_of(first.try_send(6)) == kFull);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 2);
            static_cast<void>(std::move(consumer).close());

            CRUCIBLE_TEST_ASSERT(kTest, channel.has_consumer_ended() && code_of(first.try_send(6)) == 1);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_send(7)) == kGone && code_of(first.try_send(7)) == kGone);
            CRUCIBLE_TEST_ASSERT(kTest, !first.try_push(7));

            ::fixy::FixedArray<Item, 6> const items{1, 2, 3, 4, 5, 6};
            ::fixy::View<Item const> rest{items.view()};
            CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_send_batch(rest)) == 4 && rest.size() == 2);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_send_batch(rest)) == kGone && rest.size() == 2);
            rest = rest.suffix_after(2);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_send_batch(rest)) == 0);
            static_cast<void>(std::move(first).close());
            static_cast<void>(std::move(second).close());
            std::move(producers).expect_empty("the list held two producers");
            return true;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_walked);
}

// The two counts of a channel whose sides park.
struct Waits {
    c::EventCount items{};
    c::EventCount room{};
};

// Sends the items from 0 to count, and parks while the lane is full.
template <class Ctx, class Producer>
void send_by_waiting(Ctx const& ctx, Waits& waits, Producer& producer, Item count) noexcept {
    for (Item item = 0; item < count; ++item) {
        c::push_waiting<::slot_rig::ParkAtOnce>(ctx, producer, waits.room, item);
        waits.items.notify_one(ctx);
    }
}

// Receives the items from 0 to count, and parks while the channel is empty.
template <class Ctx, class Consumer>
void receive_by_waiting(Ctx const& ctx, Waits& waits, Consumer& consumer, Item count) noexcept {
    for (Item item = 0; item < count; ++item) {
        Item code = kEmpty;
        c::wait_for<::slot_rig::ParkAtOnce>(ctx, waits.items, consumer, [&code](Consumer& lent) noexcept {
            code = code_of(lent.try_receive(kNondet));
            return code != kEmpty;
        });
        waits.room.notify_one(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, code == item);
    }
}

// The lane has two cells, so each side parks.  One end goes to a thread.  The other end stays here,
// and a closure in the continuation borrows it.
template <bool KeepsTheConsumer>
void lend_the_ends() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{2}, c::LaneCount{1}>;
    constexpr Item count = 300;
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_merge<Shape>(
        eff::testing::test().alloc, Shape::producer_count::constant<1>(),
        [&ctx](auto&, auto consumer, auto producers) noexcept {
            auto producer = producers.take_last().expect("the list holds one producer");
            Waits waits{};
            auto send = [&waits](auto const& own_ctx, auto end) noexcept {
                send_by_waiting(own_ctx, waits, end, count);
                static_cast<void>(std::move(end).close());
            };
            auto receive = [&waits](auto const& own_ctx, auto end) noexcept {
                receive_by_waiting(own_ctx, waits, end, count);
                static_cast<void>(std::move(end).close());
            };
            if constexpr (KeepsTheConsumer) {
                auto const receive_here = [&ctx, &waits, source = ::fixy::to(consumer)]() noexcept {
                    receive_by_waiting(ctx, waits, *source, count);
                };
                ::slot_rig::run_two_sides(
                    ctx,
                    [send, own = std::move(producer)](auto const& own_ctx) mutable noexcept {
                        send(own_ctx, std::move(own));
                    },
                    [&receive_here]() noexcept { receive_here(); });
                CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == kEnded);
                static_cast<void>(std::move(consumer).close());
            } else {
                auto const send_here = [&ctx, &waits, target = ::fixy::to(producer)]() noexcept {
                    send_by_waiting(ctx, waits, *target, count);
                };
                ::slot_rig::run_two_sides(
                    ctx,
                    [receive, own = std::move(consumer)](auto const& own_ctx) mutable noexcept {
                        receive(own_ctx, std::move(own));
                    },
                    [&send_here]() noexcept { send_here(); });
                static_cast<void>(std::move(producer).close());
            }
            std::move(producers).expect_empty("the list held one producer");
        }));
}

// A holder whose member returns early, so its end is lost and no rule sees it (the ends of
// fixy/concurrent/MergeChannel.h).
template <class End>
struct ForgetfulHolder final {
    End end;

    void finish(bool is_early) && noexcept {
        if (is_early) return;
        static_cast<void>(std::move(end).close());
    }
};

// The body returns while a thread with the lost end could still touch a lane, so the mint ends
// the process.  The item in the lane of a lost consumer reaches nobody.
template <bool LosesTheConsumer>
void lose_an_end() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{1}>;
    auto body = [](auto&, auto consumer, auto producers) noexcept {
        ForgetfulHolder sender{producers.take_last().expect("the list holds one producer")};
        ForgetfulHolder receiver{std::move(consumer)};
        CRUCIBLE_TEST_ASSERT(kTest, sender.end.try_push(1));
        std::move(sender).finish(!LosesTheConsumer);
        std::move(receiver).finish(LosesTheConsumer);
        std::move(producers).expect_empty("the list held one producer");
    };
    static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<1>(), body));
}

// The form of the receive of a race.
enum class Receive : std::uint8_t {
    single,
    batch,
    waiting,
};

constexpr std::size_t kMostProducers = 64;
constexpr std::uint32_t kItemsEach = 3;
using RaceShape = c::MergeOf<Item, c::LaneCells{2}, c::LaneCount{kMostProducers}>;

// What the consumer of a race got: the count of the items, and whether each one came at
// the next place of its producer.
class Arrivals {
    ::fixy::FixedArray<std::uint32_t, kMostProducers> next_{};
    std::uint64_t count_ = 0;
    bool is_in_order_ = true;

public:
    // An item holds its producer in the high word and its place in the low word.
    void take(Item item) noexcept {
        ::fixy::Index<kMostProducers> const producer =
            ::fixy::Index<kMostProducers>::check(item >> 32).expect("an item names its producer");
        is_in_order_ = is_in_order_ && next_.at(producer) == (item & 0xFFFFFFFFU);
        next_.set(producer, next_.at(producer) + 1);
        ++count_;
    }
    [[nodiscard]] bool has_each_item_of(std::uint32_t producers) const noexcept {
        return is_in_order_ && count_ == std::uint64_t{producers} * kItemsEach;
    }
};

// Receives until the stream ended.
template <Receive How, class Consumer>
[[nodiscard]] Arrivals receive_the_stream(WorkerCtx const& ctx, Consumer& consumer, c::EventCount& events) noexcept {
    Arrivals got{};
    bool has_ended = false;
    auto const end = [&has_ended](c::StreamEnded) noexcept { has_ended = true; };
    auto const wait = [](c::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; };
    while (!has_ended) {
        if constexpr (How == Receive::single) {
            consumer.try_receive(kNondet).match([&got](Item item) noexcept { got.take(item); }, wait, end);
        } else if constexpr (How == Receive::batch) {
            auto const take = [&got](::fixy::View<Item const> run) noexcept {
                for (Item const item : run)
                    got.take(item);
            };
            consumer.try_receive_batch(kNondet, take).match([](std::size_t /*count*/) noexcept {}, wait, end);
        } else {
            consumer.template receive_waiting<::slot_rig::ParkAtOnce>(ctx, events, kNondet)
                .match([&got](Item item) noexcept { got.take(item); }, end);
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == kEnded);
    return got;
}

template <Receive How>
void race_the_end(std::uint32_t producer_count) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    c::EventCount events{};
    Arrivals const got = c::mint_merge<RaceShape>(
        eff::testing::test().alloc,
        RaceShape::producer_count::check(producer_count).expect("the race has 1 to 64 producers"),
        [&ctx, &events](auto&, auto consumer, auto producers) noexcept {
            auto const push_and_end = [&events](::fixy::thread::BesideIndex index, auto producer,
                                                auto const& own_ctx) noexcept {
                for (std::uint32_t place = 0; place < kItemsEach; ++place) {
                    while (!producer.try_push(Item{index.raw()} << 32 | place))
                        CRUCIBLE_SPIN_PAUSE;
                    if constexpr (How == Receive::waiting) events.notify_all(own_ctx);
                }
                auto proof = std::move(producer).close();
                if constexpr (How == Receive::waiting) events.notify_all(own_ctx);
                return proof;
            };
            auto receive = [&ctx, &events, own = std::move(consumer)]() mutable noexcept {
                Arrivals const arrivals = receive_the_stream<How>(ctx, own, events);
                static_cast<void>(std::move(own).close());
                return arrivals;
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(producers),
                                                     push_and_end, std::move(receive))
                .match([](Arrivals arrivals) noexcept { return arrivals; },
                       [](auto /*refusal*/) noexcept -> Arrivals { ::fixy::fatal("the door starts each producer"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, got.has_each_item_of(producer_count));
}

template <Receive How>
void race_each_count() noexcept {
    struct Run {
        std::uint32_t producers = 0;
        std::uint32_t rounds = 0;
    };
    for (Run const run : ::fixy::FixedArray<Run, 5>{Run{1, 50}, Run{2, 200}, Run{3, 100}, Run{16, 20}, Run{64, 5}}) {
        for (std::uint32_t round = 0; round < run.rounds; ++round)
            race_the_end<How>(run.producers);
    }
}

// The consumer takes one item for each producer and closes.  Each producer sends until the
// consumer is gone, so the door joins each thread.
void race_the_close(std::uint32_t producer_count) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    bool const has_joined = c::mint_merge<RaceShape>(
        eff::testing::test().alloc,
        RaceShape::producer_count::check(producer_count).expect("the race has 1 to 64 producers"),
        [&ctx, producer_count](auto&, auto consumer, auto producers) noexcept {
            auto const send_until_gone = [](::fixy::thread::BesideIndex, auto producer, auto const&) noexcept {
                bool is_gone = false;
                while (!is_gone)
                    producer.try_send(7).match([](c::ItemTaken) noexcept {},
                                               [](c::LaneFull) noexcept { CRUCIBLE_SPIN_PAUSE; },
                                               [&is_gone](c::ConsumerGone) noexcept { is_gone = true; });
                CRUCIBLE_TEST_ASSERT(kTest, code_of(producer.try_send(7)) == kGone);
                return std::move(producer).close();
            };
            auto receive = [producer_count, own = std::move(consumer)]() mutable noexcept {
                for (std::uint32_t taken = 0; taken < producer_count;)
                    if (own.try_pop(kNondet).is_some()) ++taken;
                static_cast<void>(std::move(own).close());
                return true;
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(producers),
                                                     send_until_gone, std::move(receive))
                .match([](bool is_joined) noexcept { return is_joined; },
                       [](auto /*refusal*/) noexcept -> bool { ::fixy::fatal("the door starts each producer"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, has_joined);
}

}  // namespace

int main() {
    // The children start while the test has one thread.
    constexpr ::fixy::TextView kLost{"fatal invariant failed: channel.has_each_side_ended()"};
    ::fixy::check::expect_dies(kTest, lose_an_end<false>, kLost);
    ::fixy::check::expect_dies(kTest, lose_an_end<true>, kLost);
    walk_the_end();
    hand_the_consumer_on();
    walk_the_batches();
    walk_each_lane();
    walk_the_sends();
    ::fixy::check::pass(kTest, "  the walk gets each item before the end of the stream\n");
    for (std::uint32_t round = 0; round < 50; ++round) {
        lend_the_ends<true>();
        lend_the_ends<false>();
    }
    ::fixy::check::pass(kTest, "  a wait and a closure borrow each end\n");
    race_each_count<Receive::single>();
    race_each_count<Receive::batch>();
    race_each_count<Receive::waiting>();
    ::fixy::check::pass(kTest, "  each race gets the last push of each producer before the end of the stream\n");
    for (std::uint32_t round = 0; round < 100; ++round) {
        race_the_close(2);
        if (round % 10 == 0) race_the_close(16);
    }
    ::fixy::check::pass(kTest, "  each producer learns that its consumer is gone\n");
    return 0;
}
