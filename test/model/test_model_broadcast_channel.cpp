// The broadcast channel of fixy/concurrent/BroadcastChannel.h gives each item to each
// consumer, and then the end of the stream, in each execution of some small programs.
//
// test_model_broadcast_ring searches the protocol of the ring with its wrong forms.  These
// programs go through the ends of the mint, and the look at each side comes after the body.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using Item = std::uint32_t;
using WaitCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

template <std::int64_t Consumers, std::size_t Cells, class Body>
void with_broadcast(model::Run run, Body&& body) noexcept {
    using Shape = cc::BroadcastOf<Item, cc::LaneCells{Cells}, cc::LaneCount{2}>;
    auto const count = Shape::consumer_count::template constant<Consumers>();
    auto const expect_ends = [run](auto const& channel, auto const& /*key*/) noexcept {
        run.require(channel.has_each_side_ended(), "the mint found a side that did not end");
    };
    model::with_channel<Shape>(typename Shape::consumers_of_mint{eff::testing::test().alloc, count},
                               static_cast<Body&&>(body), expect_ends);
}

template <class Producer>
void send_and_close(Producer producer, Item count) noexcept {
    for (Item item = 0; item != count; ++item)
        while (!producer.try_push(item))
            CRUCIBLE_SPIN_PAUSE;
    static_cast<void>(std::move(producer).close());
}

// Receives count items, or up to the end of the stream, and closes.
template <class Consumer>
void take_and_close(model::Run run, Consumer consumer, Item count, bool is_to_the_end) noexcept {
    Item next = 0;
    bool has_ended = false;
    while (!has_ended && (is_to_the_end || next != count))
        consumer.try_receive().match(
            [run, &next](Item item) noexcept { run.require(item == next++, "an item is lost or out of order"); },
            [](cc::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
            [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    run.require(next == count, "the stream ended before an item");
    static_cast<void>(std::move(consumer).close());
}

// One consumer reads to the end of a stream of All items, and the other one closes after Early.
template <std::size_t Cells, Item All, Item Early>
void run_stream(model::Run run) noexcept {
    with_broadcast<2, Cells>(run, [run](auto&, auto producer, auto consumers) noexcept {
        auto second = consumers.take_last().expect("the channel has two consumers");
        auto first = consumers.take_last().expect("the channel has two consumers");
        model::run_owning_threads(
            run, [own = std::move(producer)]() mutable noexcept { send_and_close(std::move(own), All); },
            [run, own = std::move(first)]() mutable noexcept { take_and_close(run, std::move(own), All, true); },
            [run, own = std::move(second)]() mutable noexcept { take_and_close(run, std::move(own), Early, false); });
        std::move(consumers).expect_empty("the channel has two consumers");
    });
}

// Two live channels of one type.  A thread that holds a consumer uses a second channel before its
// first receive, so each end acts on its own channel.
void run_two_channels(model::Run run) noexcept {
    with_broadcast<1, 1>(run, [run](auto&, auto producer, auto consumers) noexcept {
        auto consumer = consumers.take_last().expect("the channel has one consumer");
        model::run_owning_threads(
            run, [own = std::move(producer)]() mutable noexcept { send_and_close(std::move(own), 2); },
            [run, own = std::move(consumer)]() mutable noexcept {
                with_broadcast<1, 1>(run, [run](auto&, auto inner, auto rest) noexcept {
                    send_and_close(std::move(inner), 1);
                    take_and_close(run, rest.take_last().expect("the channel has one consumer"), 1, true);
                    std::move(rest).expect_empty("the channel has one consumer");
                });
                take_and_close(run, std::move(own), 2, true);
            });
        std::move(consumers).expect_empty("the channel has one consumer");
    });
}

// The one consumer closes after an item, and the producer sends until it learns that.
void run_a_consumer_that_closes(model::Run run) noexcept {
    with_broadcast<1, 1>(run, [run](auto&, auto producer, auto consumers) noexcept {
        auto consumer = consumers.take_last().expect("the channel has one consumer");
        model::run_owning_threads(
            run,
            [run, own = std::move(producer)]() mutable noexcept {
                Item next = 0;
                bool is_gone = false;
                while (!is_gone)
                    own.try_send(next).match([&next](cc::ItemTaken) noexcept { ++next; },
                                             [](cc::LaneFull) noexcept { CRUCIBLE_SPIN_PAUSE; },
                                             [&is_gone](cc::ConsumerGone) noexcept { is_gone = true; });
                run.require(!own.try_push(next), "a push after the end of each consumer found room");
                static_cast<void>(std::move(own).close());
            },
            [run, own = std::move(consumer)]() mutable noexcept { take_and_close(run, std::move(own), 1, false); });
        std::move(consumers).expect_empty("the channel has one consumer");
    });
}

// The consumer parks at once.  The producer notifies after its push, and after its close or not.
template <bool NotifiesTheEnd>
void run_a_parked_consumer(model::Run run) noexcept {
    with_broadcast<1, 1>(run, [run](auto&, auto producer, auto consumers) noexcept {
        auto consumer = consumers.take_last().expect("the channel has one consumer");
        cc::EventCount events{};
        model::run_owning_threads(
            run,
            [run, &events, own = std::move(producer)]() mutable noexcept {
                WaitCtx const ctx{eff::testing::bg()};
                run.require(own.try_push(0), "the ring has room");
                events.notify_all(ctx);
                static_cast<void>(std::move(own).close());
                if constexpr (NotifiesTheEnd) events.notify_all(ctx);
            },
            [run, &events, own = std::move(consumer)]() mutable noexcept {
                WaitCtx const ctx{eff::testing::bg()};
                Item count = 0;
                for (bool has_ended = false; !has_ended;)
                    own.template receive_waiting<cc::SpinThenPark<0>>(ctx, events)
                        .match([&count](Item item) noexcept { count += item + 1; },
                               [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
                run.require(count == 1, "the consumer gets the item 0 and then the end");
                static_cast<void>(std::move(own).close());
            });
        std::move(consumers).expect_empty("the channel has one consumer");
    });
}

}  // namespace

int main() {
    model::expect_success("two consumers, one cell", run_stream<1, 2, 2>);
    model::expect_success("one consumer closes early", run_stream<1, 3, 1>);
    model::expect_success("two channels of one type", run_two_channels);
    model::expect_success("sends to a consumer that closes", run_a_consumer_that_closes);
    model::expect_success("a consumer that parks", run_a_parked_consumer<true>);
    model::expect_failure("a close with no notify", "no thread can take a step", run_a_parked_consumer<false>);
    return 0;
}
