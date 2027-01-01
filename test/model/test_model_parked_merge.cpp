// The parked merge channel of fixy/concurrent/ParkedMergeChannel.h loses no wake, in each
// execution of some small programs.
//
// Each side parks at once in each wait, so a notify that does not come leaves a thread asleep,
// and the search finds that.  The part ends searches the programs in which a close wakes the
// other side or comes last.  In the part answers, the producer waits for the answer to its last
// send before its close.  So no later notify hides a wake that this send lost.
//
// test_model_merge_channel searches the lanes and the end of the stream, which the two shapes
// share.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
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
using cc::operator""_us;
using ParkAtOnce = cc::SpinFor<0_us>;
using WaitCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
using Box = ::fixy::Box<Item>;
template <class T>
using ShapeOf = cc::ParkedMergeOf<T, cc::LaneCells{1}, cc::LaneCount{2}>;

[[nodiscard]] WaitCtx context() noexcept { return WaitCtx{eff::testing::bg()}; }

template <std::int64_t Producers, class T = Item, class Body>
void with_parked_merge(model::Run run, Body&& body) noexcept {
    using Shape = ShapeOf<T>;
    auto const expect_ends = [run](auto const& channel, auto const& /*key*/) noexcept {
        run.require(channel.has_each_side_ended(), "the mint found a side that did not end");
    };
    auto const count = Shape::producer_count::template constant<Producers>();
    model::with_channel<Shape>(typename Shape::lanes_of_mint{eff::testing::test().alloc, count},
                               static_cast<Body&&>(body), expect_ends);
}

// Sends first and the items after it, up to count of them, and closes.
template <class Producer>
void send_and_close(model::Run run, Producer producer, Item first, Item count) noexcept {
    WaitCtx const ctx = context();
    for (Item item = first; item != first + count; ++item)
        run.require(producer.template send_waiting<ParkAtOnce>(ctx, item).template is<cc::ItemTaken>(),
                    "a send found no consumer");
    static_cast<void>(std::move(producer).close(ctx));
}

// Receives to the end of the stream, whose items have the sum expected, and closes.
template <class Consumer>
void receive_and_close(model::Run run, Consumer consumer, Item expected) noexcept {
    WaitCtx const ctx = context();
    Item sum = 0;
    for (bool has_ended = false; !has_ended;)
        consumer.template receive_waiting<ParkAtOnce>(ctx).match(
            [&sum](Item item) noexcept { sum += item; }, [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    run.require(sum == expected, "an item is lost");
    static_cast<void>(std::move(consumer).close(ctx));
}

// One producer sends Count items through its one cell, so both sides park.
template <Item Count>
void run_one_producer(model::Run run) noexcept {
    with_parked_merge<1>(run, [run](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the channel has one producer");
        model::run_owning_threads(
            run, [run, own = std::move(producer)]() mutable noexcept { send_and_close(run, std::move(own), 1, Count); },
            [run, own = std::move(consumer)]() mutable noexcept {
                receive_and_close(run, std::move(own), Count * (Count + 1) / 2);
            });
        std::move(producers).expect_empty("the channel has one producer");
    });
}

// Two producers send one item each.  Only the last close wakes a consumer that waits for the end.
void run_two_producers(model::Run run) noexcept {
    with_parked_merge<2>(run, [run](auto&, auto consumer, auto producers) noexcept {
        auto second = producers.take_last().expect("the channel has two producers");
        auto first = producers.take_last().expect("the channel has two producers");
        model::run_owning_threads(
            run, [run, own = std::move(first)]() mutable noexcept { send_and_close(run, std::move(own), 1, 1); },
            [run, own = std::move(second)]() mutable noexcept { send_and_close(run, std::move(own), 2, 1); },
            [run, own = std::move(consumer)]() mutable noexcept { receive_and_close(run, std::move(own), 3); });
        std::move(producers).expect_empty("the channel has two producers");
    });
}

// The consumer closes with no receive.  A producer that waits for room learns it and ends.
void run_a_consumer_that_closes(model::Run run) noexcept {
    with_parked_merge<1>(run, [run](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the channel has one producer");
        model::run_owning_threads(
            run,
            [run, own = std::move(producer)]() mutable noexcept {
                WaitCtx const ctx = context();
                run.require(own.try_push(ctx, 1), "the empty lane has room");
                run.require(own.template send_waiting<ParkAtOnce>(ctx, 2).template is<cc::ConsumerGone>(),
                            "a full lane took an item with no receive");
                static_cast<void>(std::move(own).close(ctx));
            },
            [own = std::move(consumer)]() mutable noexcept { static_cast<void>(std::move(own).close(context())); });
        std::move(producers).expect_empty("the channel has one producer");
    });
}

// A number as an item of the channel, and the number of such an item.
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

// The door of a send.  A waiting send into a full lane waits for room first.
enum class Door : std::uint8_t {
    push,
    send,
    waiting,
};

// Sends one item through a door.  The programs call the two doors with no wait on an empty lane.
template <class T, Door Through, class Producer>
void send_through(model::Run run, Producer& producer, WaitCtx const& ctx, Item number) noexcept {
    auto const taken = [](cc::ItemTaken) noexcept {};
    auto const refused = [](auto /*refusal*/) noexcept { ::fixy::fatal("the lane takes the item"); };
    if constexpr (Through == Door::waiting) {
        producer.template send_waiting<ParkAtOnce>(ctx, item_of<T>(number)).match(taken, refused);
    } else if constexpr (Through == Door::send) {
        producer.try_send(ctx, item_of<T>(number)).match(taken, refused, refused);
    } else if constexpr (cc::ChannelBox<T>) {
        producer.try_push(ctx, item_of<T>(number)).expect_none("the lane takes the item");
    } else {
        run.require(producer.try_push(ctx, number), "the lane takes the item");
    }
}

// One producer sends Count items through a door, and it closes only after the consumer answered
// that it received each of them.
template <class T, Door Through, Item Count>
void run_an_answer(model::Run run) noexcept {
    ::fixy::Atomic<Item> answer{0};
    with_parked_merge<1, T>(run, [run, &answer](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the channel has one producer");
        model::run_owning_threads(
            run,
            [run, &answer, own = std::move(producer)]() mutable noexcept {
                WaitCtx const ctx = context();
                for (Item number = 1; number <= Count; ++number)
                    send_through<T, Through>(run, own, ctx, number);
                while (answer.load_acquire() == 0)
                    CRUCIBLE_SPIN_PAUSE;
                static_cast<void>(std::move(own).close(ctx));
            },
            [run, &answer, own = std::move(consumer)]() mutable noexcept {
                WaitCtx const ctx = context();
                Item sum = 0;
                for (Item received = 0; received < Count; ++received)
                    own.template receive_waiting<ParkAtOnce>(ctx).match(
                        [&sum](T item) noexcept { sum += number_of(item); },
                        [run](cc::StreamEnded) noexcept { run.require(false, "the stream ended before its items"); });
                run.require(sum == Count * (Count + 1) / 2, "an item is lost");
                answer.store_release(1);
                static_cast<void>(std::move(own).close(ctx));
            });
        std::move(producers).expect_empty("the channel has one producer");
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

using Channel = ShapeOf<Item>::channel<model::ModelBrand>;
struct LooseEnds final {
    HandOver<Channel::ProducerEnd> sender{};
    HandOver<Channel::ConsumerEnd> receiver{};
    ::fixy::Atomic<Item> is_open{0};

    void wait() const noexcept {
        while (is_open.load_acquire() == 0)
            CRUCIBLE_SPIN_PAUSE;
    }
};

// Gives the ends away and waits only until each of them counted itself out.
[[gnu::noinline]] void open_with_no_join(model::Run run, LooseEnds& loose) noexcept {
    with_parked_merge<1>(run, [&loose](auto& channel, auto consumer, auto producers) noexcept {
        loose.sender.give(producers.take_last().expect("the channel has one producer"));
        loose.receiver.give(std::move(consumer));
        std::move(producers).expect_empty("the channel has one producer");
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

// No join comes before the end of the channel, and the channel stands in a frame of the first
// thread.  The thread then writes over that frame.  So a touch of the channel after the last
// step of a close is a data race.
void run_with_no_join(model::Run run) noexcept {
    LooseEnds loose{};
    run.threads(
        [&]() noexcept {
            open_with_no_join(run, loose);
            run.require(write_over_ended_frames(1) == 8, "the frame holds its own words");
        },
        [&]() noexcept {
            loose.wait();
            send_and_close(run, loose.sender.take(), 1, 1);
        },
        [&]() noexcept {
            loose.wait();
            receive_and_close(run, loose.receiver.take(), 1);
        });
}

}  // namespace

int main() {
    if (model::is_part_run("ends")) {
        model::expect_success("two producers, one item each", run_two_producers, {.preemptions = 1});
        model::expect_success("a consumer that closes", run_a_consumer_that_closes);
        return 0;
    }
    if (model::is_part_run("no-join")) {
        model::expect_success("a channel that ends with no join", run_with_no_join, {.preemptions = 2});
        return 0;
    }
    if (model::is_part_run("answers")) {
        model::expect_success("the answer to a push of a value", run_an_answer<Item, Door::push, 1>);
        model::expect_success("the answer to a send of a value", run_an_answer<Item, Door::send, 1>);
        model::expect_success("the answer to a value after a wait", run_an_answer<Item, Door::waiting, 2>);
        return 0;
    }
    if (model::is_part_run("box_answers")) {
        model::expect_success("the answer to a push of a Box", run_an_answer<Box, Door::push, 1>);
        model::expect_success("the answer to a send of a Box", run_an_answer<Box, Door::send, 1>);
        model::expect_success("the answer to a Box after a wait", run_an_answer<Box, Door::waiting, 2>);
        return 0;
    }
    // The one long search splits by the thread of its first step.
    if (model::is_part_run("two_items")) {
        model::expect_success("one producer, two items", run_one_producer<2>,
                              {.preemptions = 2, .part = model::search_part_of_run()});
        return 0;
    }
    // The consumer waits for the item 2 while the producer waits for the room of the item 3.
    model::expect_success("one producer, three items", run_one_producer<3>, {.preemptions = 1});
    return 0;
}
