// Tests of the parked merge channel of fixy/concurrent/ParkedMergeChannel.h.
//
//   race_a_full_channel   Three producers send values through lanes of four cells to a slow
//                         consumer, so each side parks.  Each item comes in the order of its
//                         producer, and then the end of the stream.
//   race_the_boxes        The same with two producers of Boxes.
//   close_beside_waiters  Each of three producers parks on the room of its own lane.  The close of
//                         the consumer wakes all of them, and each one learns that it is gone.
//   walk_the_deadlines    A send into a full lane and a receive with no item end at their deadline.
//                         The end of the stream ends a wait that takes no item.
//   walk_the_refusals     A full lane and a consumer that is gone give the Box back.
//   walk_a_gone_consumer  A send of a value names a consumer that is gone, also with a deadline.
//   lose_an_end           A producer or the consumer ends with no close, and the destructor of its
//                         inner end ends the process.
//
// test_model_parked_merge searches the wakes.  test_merge_channel_race runs 64 producers.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include "../foundation/philox_stream.h"
#include "deadline_spin.h"
#include "slot_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::slot_rig::ParkAtOnce;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
using Box = ::fixy::Box<Item>;
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;
constexpr std::uint64_t kStepNanos = 1000000;

constexpr std::size_t kMostProducers = 4;
template <class T, c::LaneCells Cells>
using ShapeOf = c::ParkedMergeOf<T, Cells, c::LaneCount{kMostProducers}>;

// The ends of a channel of values and of one of Boxes, for the checks of their doors.
struct CheckBrand final {};
using ValueProducer = ShapeOf<Item, c::LaneCells{4}>::channel<CheckBrand>::ProducerEnd;
using ValueConsumer = ShapeOf<Item, c::LaneCells{4}>::channel<CheckBrand>::ConsumerEnd;
using BoxProducer = ShapeOf<Box, c::LaneCells{4}>::channel<CheckBrand>::ProducerEnd;

// A push can wake a thread, a wait can park, and a receive reads the schedule of the producers.
template <class Ctx>
concept Pushes = requires(ValueProducer& producer, Ctx const& ctx, Item const& item) { producer.try_push(ctx, item); };
template <class Ctx>
concept SendsWaiting = requires(ValueProducer& producer, Ctx const& ctx, Item const& item) {
    producer.template send_waiting<ParkAtOnce>(ctx, item);
};
template <class Ctx>
concept Receives = requires(ValueConsumer& consumer, Ctx const& ctx) { consumer.try_receive(ctx); };
template <class Ctx>
concept ReceivesWaiting =
    requires(ValueConsumer& consumer, Ctx const& ctx) { consumer.template receive_waiting<ParkAtOnce>(ctx); };
using NoScheduleCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;
using NoParkCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
static_assert(Pushes<WorkerCtx> && SendsWaiting<WorkerCtx> && Receives<WorkerCtx> && ReceivesWaiting<WorkerCtx>);
static_assert(!Receives<NoScheduleCtx> && !ReceivesWaiting<NoScheduleCtx>);
static_assert(!Pushes<NoParkCtx> && !SendsWaiting<NoParkCtx> && !Receives<NoParkCtx> && !ReceivesWaiting<NoParkCtx>);

// A push of a Box takes it, so a name or a const Box is refused.
template <class Given>
concept TakesABox = requires(BoxProducer& producer, WorkerCtx const& ctx, Given given) {
    producer.try_push(ctx, static_cast<Given>(given));
};
static_assert(TakesABox<Box&&> && !TakesABox<Box&> && !TakesABox<Box const&>);

// The item of a producer: its index in the high word and its place in the low word.
[[nodiscard]] Item item_of(::fixy::thread::BesideIndex producer, Item place) noexcept {
    return Item{producer.raw()} << 32 | place;
}

// Takes the items of each producer, which come in its order with no gap.
class NextPlaces final {
    ::fixy::FixedArray<Item, kMostProducers> next_{};
    Item count_ = 0;

public:
    void take(Item item) noexcept {
        auto const producer = ::fixy::Index<kMostProducers>::check(item >> 32).expect("an item names its producer");
        CRUCIBLE_TEST_ASSERT(kTest, (item & 0xFFFFFFFFu) == next_.at(producer));
        next_.set(producer, next_.at(producer) + 1);
        ++count_;
    }
    [[nodiscard]] Item count() const noexcept { return count_; }
};

// A delay of the consumer: short for most items and long for some, so the producers park.
void delay(::crucible::test::PhiloxStream& delays) noexcept {
    std::uint64_t const turns = delays.below(100) < 90 ? delays.below(200) : 2000 + delays.below(10000);
    for (std::uint64_t turn = 0; turn < turns; ++turn)
        CRUCIBLE_SPIN_PAUSE;
}

// Gives each producer to feed on a thread of its own, and the consumer to drain on this thread.
template <class Consumer, class Producers, class Feed, class Drain>
[[nodiscard]] Item run_beside_the_consumer(WorkerCtx const& ctx, Consumer consumer, Producers producers,
                                           Feed const& feed, Drain const& drain) noexcept {
    auto beside = [&drain, own = std::move(consumer)]() mutable noexcept -> Item { return drain(std::move(own)); };
    return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(producers), feed,
                                             std::move(beside))
        .match([](Item value) noexcept { return value; },
               [](auto /*refusal*/) noexcept -> Item { ::fixy::fatal("the door starts each producer"); });
}

// Receives to the end of the stream, closes, and gives the count of the items.  value_of gives
// the item of what a receive gave.
template <class Consumer, class ValueOf>
[[nodiscard]] Item drain_slowly(WorkerCtx const& ctx, Consumer consumer, std::uint32_t seed,
                                ValueOf const& value_of) noexcept {
    ::crucible::test::PhiloxStream delays{seed};
    NextPlaces next{};
    for (bool has_ended = false; !has_ended;) {
        consumer.template receive_waiting<ParkAtOnce>(ctx).match(
            [&next, &value_of](auto got) noexcept { next.take(value_of(std::move(got))); },
            [&has_ended](c::StreamEnded) noexcept { has_ended = true; });
        delay(delays);
    }
    static_cast<void>(std::move(consumer).close(ctx));
    return next.count();
}

void race_a_full_channel() noexcept {
    using Shape = ShapeOf<Item, c::LaneCells{4}>;
    constexpr Item kItemsEach = 1000;
    WorkerCtx const ctx{eff::testing::bg()};
    auto const feed = [](::fixy::thread::BesideIndex index, auto producer, auto const& own_ctx) noexcept {
        for (Item place = 0; place < kItemsEach; ++place) {
            auto const sent = producer.template send_waiting<ParkAtOnce>(own_ctx, item_of(index, place));
            CRUCIBLE_TEST_ASSERT(kTest, sent.template is<c::ItemTaken>());
        }
        return std::move(producer).close(own_ctx);
    };
    auto const drain = [&ctx](auto consumer) noexcept {
        return drain_slowly(ctx, std::move(consumer), 71, [](Item item) noexcept { return item; });
    };
    auto body = [&ctx, &feed, &drain](auto&, auto consumer, auto producers) noexcept {
        return run_beside_the_consumer(ctx, std::move(consumer), std::move(producers), feed, drain);
    };
    auto const three = Shape::producer_count::constant<3>();
    CRUCIBLE_TEST_ASSERT(kTest, c::mint_merge<Shape>(eff::testing::test().alloc, three, body) == 3 * kItemsEach);
}

void race_the_boxes() noexcept {
    using Shape = ShapeOf<Box, c::LaneCells{4}>;
    constexpr Item kBoxesEach = 500;
    WorkerCtx const ctx{eff::testing::bg()};
    auto const feed = [](::fixy::thread::BesideIndex index, auto producer, auto const& own_ctx) noexcept {
        for (Item place = 0; place < kBoxesEach; ++place) {
            Box box = ::fixy::mint_box<Item>(eff::testing::test().alloc, item_of(index, place));
            producer.template send_waiting<ParkAtOnce>(own_ctx, std::move(box))
                .match([](c::ItemTaken) noexcept {},
                       [](auto /*gone*/) noexcept { ::fixy::fatal("the consumer receives each Box"); });
        }
        return std::move(producer).close(own_ctx);
    };
    auto const drain = [&ctx](auto consumer) noexcept {
        return drain_slowly(ctx, std::move(consumer), 81, [](Box const& box) noexcept { return *box; });
    };
    auto body = [&ctx, &feed, &drain](auto&, auto consumer, auto producers) noexcept {
        return run_beside_the_consumer(ctx, std::move(consumer), std::move(producers), feed, drain);
    };
    auto const on_rest = [](Box) noexcept { ::fixy::fatal("the consumer received each Box"); };
    auto const two = Shape::producer_count::constant<2>();
    Item const count = c::mint_merge<Shape>(eff::testing::test().alloc, kNondet, two, on_rest, body);
    CRUCIBLE_TEST_ASSERT(kTest, count == 2 * kBoxesEach);
}

void close_beside_waiters() noexcept {
    using Shape = ShapeOf<Item, c::LaneCells{2}>;
    WorkerCtx const ctx{eff::testing::bg()};
    auto const feed = [](::fixy::thread::BesideIndex, auto producer, auto const& own_ctx) noexcept {
        while (producer.try_push(own_ctx, 1)) {}
        auto const sent = producer.template send_waiting<ParkAtOnce>(own_ctx, 2);
        CRUCIBLE_TEST_ASSERT(kTest, sent.template is<c::ConsumerGone>());
        return std::move(producer).close(own_ctx);
    };
    auto body = [&ctx, &feed](auto& channel, auto consumer, auto producers) noexcept {
        // Each lane has a waiter of its own before the close.
        auto const drain = [&ctx, &channel](auto own) noexcept {
            while (channel.count_parked_lanes(kNondet) != 3)
                CRUCIBLE_SPIN_PAUSE;
            static_cast<void>(std::move(own).close(ctx));
            return Item{0};
        };
        return run_beside_the_consumer(ctx, std::move(consumer), std::move(producers), feed, drain);
    };
    static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<3>(), body));
}

// A deadline that passes after one step of the test.
[[nodiscard]] ::fixy::futex::Deadline after_a_step(WorkerCtx const& ctx) noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx);
    return ::fixy::futex::Deadline::after(clock, kNondet, kStepNanos).expect("the clock reads");
}

void walk_the_deadlines() noexcept {
    using Shape = ShapeOf<Item, c::LaneCells{2}>;
    WorkerCtx const ctx{eff::testing::bg()};
    auto body = [&ctx](auto& channel, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the channel has one producer");
        auto const wait_for_item = [&ctx](auto& waiter) noexcept {
            return waiter.template wait_for_item_until<ParkAtOnce>(ctx, after_a_step(ctx));
        };
        CRUCIBLE_TEST_ASSERT(
            kTest,
            consumer.template receive_waiting_until<ParkAtOnce>(ctx, after_a_step(ctx)).template is<c::RingEmpty>());
        CRUCIBLE_TEST_ASSERT(kTest, wait_for_item(consumer) == c::EventWaitEnd::deadline_passed);
        // A spin that is longer than its deadline ends there, in each door.
        using deadline_spin::LongestSpin;
        auto const wait_two_times = [&ctx](::fixy::futex::Deadline const& near, auto& end) noexcept {
            CRUCIBLE_TEST_ASSERT(
                kTest, end.template receive_waiting_until<LongestSpin>(ctx, near).template is<c::RingEmpty>());
            CRUCIBLE_TEST_ASSERT(kTest, end.template wait_for_item_until<LongestSpin>(ctx, near)
                                            == c::EventWaitEnd::deadline_passed);
        };
        CRUCIBLE_TEST_ASSERT(kTest, deadline_spin::ends_at_the_deadline(ctx, wait_two_times, consumer));
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(ctx, 1) && producer.try_push(ctx, 2));
        CRUCIBLE_TEST_ASSERT(
            kTest,
            producer.template send_waiting_until<ParkAtOnce>(ctx, 3, after_a_step(ctx)).template is<c::LaneFull>());
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_send(ctx, 3).template is<c::LaneFull>());
        auto const send_again = [&ctx](::fixy::futex::Deadline const& near, auto& end) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest,
                                 end.template send_waiting_until<LongestSpin>(ctx, 3, near).template is<c::LaneFull>());
        };
        CRUCIBLE_TEST_ASSERT(kTest, deadline_spin::ends_at_the_deadline(ctx, send_again, producer));
        CRUCIBLE_TEST_ASSERT(kTest, wait_for_item(consumer) == c::EventWaitEnd::notified);
        Item sum = 0;
        auto const add = [&sum](Item item) noexcept { sum += item; };
        consumer.template receive_waiting_until<ParkAtOnce>(ctx, after_a_step(ctx))
            .match(add, [](c::RingEmpty) noexcept {}, [](c::StreamEnded) noexcept {});
        sum += consumer.try_pop(ctx).expect("the lane holds a second item");
        // The pop with no item publishes the tail of the lane, so the lane has room.
        CRUCIBLE_TEST_ASSERT(kTest, sum == 3 && consumer.try_pop(ctx).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, consumer.try_receive(ctx).template is<c::RingEmpty>());
        CRUCIBLE_TEST_ASSERT(
            kTest,
            producer.template send_waiting_until<ParkAtOnce>(ctx, 3, after_a_step(ctx)).template is<c::ItemTaken>());
        static_cast<void>(std::move(producer).close(ctx));
        CRUCIBLE_TEST_ASSERT(kTest, channel.has_stream_ended() && !channel.has_each_side_ended());
        consumer.try_receive(ctx).match(add, [](c::RingEmpty) noexcept {}, [](c::StreamEnded) noexcept {});
        CRUCIBLE_TEST_ASSERT(kTest, sum == 6 && consumer.try_receive(ctx).template is<c::StreamEnded>());
        // The end of the stream ends a wait that takes no item, and a pop finds no item.
        CRUCIBLE_TEST_ASSERT(kTest, wait_for_item(consumer) == c::EventWaitEnd::notified);
        CRUCIBLE_TEST_ASSERT(kTest, consumer.try_pop(ctx).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, !channel.has_parked_consumer(kNondet));
        static_cast<void>(std::move(consumer).close(ctx));
        CRUCIBLE_TEST_ASSERT(kTest, channel.has_each_side_ended());
        std::move(producers).expect_empty("the channel has one producer");
    };
    static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<1>(), body));
}

void walk_the_refusals() noexcept {
    using Shape = ShapeOf<Box, c::LaneCells{2}>;
    WorkerCtx const ctx{eff::testing::bg()};
    auto const box_of = [](Item item) noexcept { return ::fixy::mint_box<Item>(eff::testing::test().alloc, item); };
    Item back = 0;
    Item rest = 0;
    auto body = [&ctx, &box_of, &back](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the channel has one producer");
        auto const add_back = [&back](auto refusal) noexcept {
            Box const box = std::move(refusal).take_item();
            back += *box;
        };
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(ctx, box_of(1)).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(ctx, box_of(2)).is_none());
        Box const refused = producer.try_push(ctx, box_of(10)).expect("a full lane gives the Box back");
        CRUCIBLE_TEST_ASSERT(kTest, *refused == 10);
        producer.try_send(ctx, box_of(100)).match([](c::ItemTaken) noexcept {}, add_back, add_back);
        CRUCIBLE_TEST_ASSERT(kTest, back == 100);
        static_cast<void>(std::move(consumer).close(ctx));
        producer.template send_waiting<ParkAtOnce>(ctx, box_of(1000)).match([](c::ItemTaken) noexcept {}, add_back);
        // A send with a deadline names the consumer that is gone, and not a full lane.
        producer.template send_waiting_until<ParkAtOnce>(ctx, box_of(10000), after_a_step(ctx))
            .match([](c::ItemTaken) noexcept {},
                   [](c::GivenBack<c::LaneFull, Box>) noexcept { ::fixy::fatal("the consumer is gone"); }, add_back);
        static_cast<void>(std::move(producer).close(ctx));
        std::move(producers).expect_empty("the channel has one producer");
    };
    static_cast<void>(c::mint_merge<Shape>(
        eff::testing::test().alloc, kNondet, Shape::producer_count::constant<1>(),
        [&rest](Box box) noexcept { rest += *box; }, body));
    CRUCIBLE_TEST_ASSERT(kTest, back == 11100 && rest == 3);
}

// The same answers for a value, which stays with its sender.
void walk_a_gone_consumer() noexcept {
    using Shape = ShapeOf<Item, c::LaneCells{2}>;
    WorkerCtx const ctx{eff::testing::bg()};
    auto body = [&ctx](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the channel has one producer");
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(ctx, 1) && producer.try_push(ctx, 2));
        static_cast<void>(std::move(consumer).close(ctx));
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_send(ctx, 3).template is<c::ConsumerGone>());
        CRUCIBLE_TEST_ASSERT(
            kTest,
            producer.template send_waiting_until<ParkAtOnce>(ctx, 3, after_a_step(ctx)).template is<c::ConsumerGone>());
        static_cast<void>(std::move(producer).close(ctx));
        std::move(producers).expect_empty("the channel has one producer");
    };
    static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<1>(), body));
}

// A holder whose member returns early, so its end is lost and no rule sees it.
template <class End>
struct ForgetfulHolder final {
    End end;

    void finish(WorkerCtx const& ctx, bool is_early) && noexcept {
        if (is_early) return;
        static_cast<void>(std::move(end).close(ctx));
    }
};

template <class T, bool LosesTheConsumer>
void lose_an_end() noexcept {
    using Shape = ShapeOf<T, c::LaneCells{2}>;
    auto body = [](auto&, auto consumer, auto producers) noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        ForgetfulHolder sender{producers.take_last().expect("the list holds one producer")};
        ForgetfulHolder receiver{std::move(consumer)};
        std::move(sender).finish(ctx, !LosesTheConsumer);
        std::move(receiver).finish(ctx, LosesTheConsumer);
        std::move(producers).expect_empty("the list held one producer");
    };
    auto const count = Shape::producer_count::template constant<1>();
    if constexpr (c::ChannelBox<T>) {
        static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, kNondet, count, [](T) noexcept {}, body));
    } else {
        static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, count, body));
    }
}

}  // namespace

int main() {
    // The children start while the test has one thread.
    constexpr ::fixy::TextView kLostProducer{"a producer of a merge channel ended with no close"};
    constexpr ::fixy::TextView kLostConsumer{"the consumer of a merge channel ended with no close"};
    ::fixy::check::expect_dies(kTest, lose_an_end<Item, false>, kLostProducer);
    ::fixy::check::expect_dies(kTest, lose_an_end<Item, true>, kLostConsumer);
    ::fixy::check::expect_dies(kTest, lose_an_end<Box, false>, kLostProducer);
    ::fixy::check::expect_dies(kTest, lose_an_end<Box, true>, kLostConsumer);
    walk_the_deadlines();
    walk_the_refusals();
    walk_a_gone_consumer();
    ::fixy::check::pass(kTest, "  each refusal and each deadline has its answer\n");
    race_a_full_channel();
    race_the_boxes();
    for (std::uint32_t round = 0; round < 20; ++round)
        close_beside_waiters();
    ::fixy::check::pass(kTest, "test_parked_merge_channel: PASSED\n");
    return 0;
}
