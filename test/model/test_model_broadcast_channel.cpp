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
using cc::operator""_us;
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

// Parks at once in each wait, up to the end of the stream.
template <class Consumer>
void take_parked(model::Run run, Consumer consumer, cc::GroupEventCount& events) noexcept {
    WaitCtx const ctx{eff::testing::bg()};
    Item count = 0;
    for (bool has_ended = false; !has_ended;)
        consumer.template receive_waiting<cc::SpinFor<0_us>>(ctx, events)
            .match([&count](Item item) noexcept { count += item + 1; },
                   [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    run.require(count == 1, "the consumer gets the item 0 and then the end");
    static_cast<void>(std::move(consumer).close());
}

// One or two consumers park on one event count.  The producer notifies after its push, and after
// its close or not.
template <std::int64_t Consumers, bool NotifiesTheEnd>
void run_parked_consumers(model::Run run) noexcept {
    with_broadcast<Consumers, 1>(run, [run](auto&, auto producer, auto consumers) noexcept {
        cc::GroupEventCount events{};
        auto send = [run, &events, own = std::move(producer)]() mutable noexcept {
            WaitCtx const ctx{eff::testing::bg()};
            run.require(own.try_push(0), "the ring has room");
            events.notify_all(ctx);
            static_cast<void>(std::move(own).close());
            if constexpr (NotifiesTheEnd) events.notify_all(ctx);
        };
        auto last = consumers.take_last().expect("the channel has a consumer");
        auto take = [run, &events, own = std::move(last)]() mutable noexcept {
            take_parked(run, std::move(own), events);
        };
        if constexpr (Consumers == 1) {
            model::run_owning_threads(run, std::move(send), std::move(take));
        } else {
            auto first = consumers.take_last().expect("the channel has two consumers");
            model::run_owning_threads(run, std::move(send), std::move(take),
                                      [run, &events, own = std::move(first)]() mutable noexcept {
                                          take_parked(run, std::move(own), events);
                                      });
        }
        std::move(consumers).expect_empty("each consumer has a thread");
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

// No join comes before the end of the channel.  The body waits only until the look finds the end
// of each side, and then the ring goes away beside the two threads.  So the orders of the look
// alone put each access of the two threads before that.  A consumer that reads the end passes
// on what the producer did.  One that closes at once does not, so there the look needs the end
// of the producer itself.
template <bool ClosesAtOnce>
void run_with_no_join(model::Run run) noexcept {
    using Channel = cc::BroadcastOf<Item, cc::LaneCells{1}, cc::LaneCount{2}>::channel<model::ModelBrand>;
    HandOver<Channel::ProducerEnd> sender{};
    HandOver<Channel::ConsumerEnd> receiver{};
    ::fixy::Atomic<Item> is_open{0};
    auto const wait_for_the_ends = [&is_open]() noexcept {
        while (is_open.load_acquire() == 0)
            CRUCIBLE_SPIN_PAUSE;
    };
    run.threads(
        [&]() noexcept {
            with_broadcast<1, 1>(run, [&](auto& channel, auto producer, auto consumers) noexcept {
                sender.give(std::move(producer));
                receiver.give(consumers.take_last().expect("the channel has one consumer"));
                std::move(consumers).expect_empty("the channel has one consumer");
                is_open.store_release(1);
                while (!channel.has_each_side_ended())
                    CRUCIBLE_SPIN_PAUSE;
            });
        },
        [&]() noexcept {
            wait_for_the_ends();
            auto producer = sender.take();
            // With no consumer left, a loop of the push has no end.
            if constexpr (ClosesAtOnce) static_cast<void>(producer.try_push(0));
            send_and_close(std::move(producer), ClosesAtOnce ? 0 : 2);
        },
        [&]() noexcept {
            wait_for_the_ends();
            take_and_close(run, receiver.take(), ClosesAtOnce ? 0 : 2, !ClosesAtOnce);
        });
}
void run_each_with_no_join(model::Run run) noexcept {
    return run.pick(2) == 0 ? run_with_no_join<false>(run) : run_with_no_join<true>(run);
}

}  // namespace

int main() {
    if (model::is_part_run("orders")) {
        // test_model_broadcast_ring takes each other order of the file.
        model::expect_orders("BroadcastRing.h", "", run_each_with_no_join, model::Limits{},
                             {.from = "has_each_side_ended", .until = "walk_"});
        return 0;
    }
    model::expect_success("two consumers, one cell", run_stream<1, 2, 2>);
    model::expect_success("one consumer closes early", run_stream<1, 3, 1>);
    model::expect_success("two channels of one type", run_two_channels);
    model::expect_success("sends to a consumer that closes", run_a_consumer_that_closes);
    model::expect_success("a consumer that parks", run_parked_consumers<1, true>);
    model::expect_failure("a close with no notify", "no thread can take a step", run_parked_consumers<1, false>);
    model::expect_success("two consumers that park", run_parked_consumers<2, true>, {.preemptions = 1});
    model::expect_success("a channel that ends with no join", run_each_with_no_join);
    return 0;
}
