// The merge channel of fixy/concurrent/MergeChannel.h gives each item one time, in the
// order of its producer, and then the end of the stream, in each execution of some small
// programs.
//
// Each producer pushes its items and closes directly after the last one, and the consumer
// receives from the start.  So the search meets each order of the last push, the step of the
// count, the empty walk and the read of the count.  A lane has one or two cells, so a
// producer also waits for room.  One program parks its consumer.
//
// In the last programs the consumer closes first.  A producer that sends then learns it in
// each execution, and a producer that pushes in a loop waits for ever.  With Boxes, each one
// goes to the consumer, back to its producer or to the taker of the rest.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using cc::operator""_us;

using Item = std::uint32_t;
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

// The merge channel of a program.  on_rest takes the Boxes that are left, and a channel of
// values has no taker of them.
template <class Shape, class Body>
void with_merge(typename Shape::producer_count count, Body&& body) noexcept {
    model::with_channel<Shape>(typename Shape::lanes_of_mint{eff::testing::test().alloc, count},
                               static_cast<Body&&>(body), [](auto const& /*channel*/, auto const& /*key*/) noexcept {});
}
template <class Shape, class Body, class OnRest>
void with_box_merge(typename Shape::producer_count count, OnRest on_rest, Body&& body) noexcept {
    model::with_channel<Shape>(
        typename Shape::lanes_of_mint{eff::testing::test().alloc, count}, static_cast<Body&&>(body),
        [&on_rest](auto& channel, auto const& key) noexcept { channel.give_rest(key, kNondet, on_rest); });
}

// The items that a consumer took.  The item k of the producer p is 10 * p + k.
template <std::size_t Producers>
class Taken final {
    model::Run run_;
    ::fixy::FixedArray<Item, Producers> next_{};
    std::uint32_t count_ = 0;

public:
    explicit Taken(model::Run run) noexcept : run_{run} {}
    void take(Item item) noexcept {
        auto const producer = ::fixy::Index<Producers>::check(item / 10).expect("an item names its producer");
        run_.require(next_.at(producer) == item % 10, "an item is lost or out of order");
        next_.set(producer, next_.at(producer) + 1);
        ++count_;
    }
    void expect_all(std::uint32_t all) noexcept { run_.require(count_ == all, "the stream ended before an item"); }
};

template <class Producer>
void push_and_close(Producer producer, Item own, Item each) noexcept {
    for (Item place = 0; place < each; ++place)
        while (!producer.try_push(own * 10 + place))
            CRUCIBLE_SPIN_PAUSE;
    static_cast<void>(std::move(producer).close());
}

// The form of the receives of a program.
enum class Receive : std::uint8_t {
    single,
    batch,
};

// Receives until the stream ends, asks for all items of the producers, and closes.
template <Receive How, std::size_t Producers, class Consumer>
void take_the_stream(model::Run run, Consumer consumer, std::uint32_t all) noexcept {
    Taken<Producers> taken{run};
    bool has_ended = false;
    auto const wait = [](cc::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; };
    auto const end = [&has_ended](cc::StreamEnded) noexcept { has_ended = true; };
    while (!has_ended) {
        if constexpr (How == Receive::single) {
            consumer.try_receive(kNondet).match([&taken](Item item) noexcept { taken.take(item); }, wait, end);
        } else {
            auto const take = [&taken](::fixy::View<Item const> items) noexcept {
                for (Item const item : items)
                    taken.take(item);
            };
            consumer.try_receive_batch(kNondet, take).match([](std::size_t /*count*/) noexcept {}, wait, end);
        }
    }
    taken.expect_all(all);
    static_cast<void>(std::move(consumer).close());
}

template <Receive How, std::size_t Cells, Item Each>
void run_one_producer(model::Run run) noexcept {
    using Shape = cc::MergeOf<Item, cc::LaneCells{Cells}, cc::LaneCount{1}>;
    with_merge<Shape>(
        Shape::producer_count::template constant<1>(), [run](auto&, auto consumer, auto producers) noexcept {
            auto producer = producers.take_last().expect("the channel has one producer");
            model::run_owning_threads(
                run, [own = std::move(producer)]() mutable noexcept { push_and_close(std::move(own), 0, Each); },
                [run, own = std::move(consumer)]() mutable noexcept {
                    take_the_stream<How, 1>(run, std::move(own), Each);
                });
            std::move(producers).expect_empty("the channel has one producer");
        });
}

template <Receive How>
void run_two_producers(model::Run run) noexcept {
    using Shape = cc::MergeOf<Item, cc::LaneCells{1}, cc::LaneCount{2}>;
    with_merge<Shape>(Shape::producer_count::constant<2>(), [run](auto&, auto consumer, auto producers) noexcept {
        auto second = producers.take_last().expect("the channel has two producers");
        auto first = producers.take_last().expect("the channel has two producers");
        model::run_owning_threads(
            run, [own = std::move(first)]() mutable noexcept { push_and_close(std::move(own), 0, 1); },
            [own = std::move(second)]() mutable noexcept { push_and_close(std::move(own), 1, 1); },
            [run, own = std::move(consumer)]() mutable noexcept { take_the_stream<How, 2>(run, std::move(own), 2); });
        std::move(producers).expect_empty("the channel has two producers");
    });
}

// The producer pushes one item more than a closed consumer and its lane can take.
struct PushEachItem final {
    template <Item Cells, Item Received, class Producer>
    static void run(model::Run /*run*/, Producer producer) noexcept {
        for (Item item = 0; item <= Received + Cells; ++item)
            while (!producer.try_push(item))
                CRUCIBLE_SPIN_PAUSE;
        static_cast<void>(std::move(producer).close());
    }
};

// Sends one item, or a batch of two, and gives the count of the items that the lane took.  No
// value says that the consumer is gone.
enum class SendForm : std::uint8_t {
    single,
    batch,
};
template <SendForm How, class Producer>
[[nodiscard]] ::fixy::Option<Item> send_once(Producer& producer, Item item) noexcept {
    using Answer = ::fixy::Option<Item>;
    auto const wait = [](cc::LaneFull) noexcept {
        CRUCIBLE_SPIN_PAUSE;
        return Answer::some(Item{0});
    };
    auto const stop = [](cc::ConsumerGone) noexcept { return Answer{::fixy::none}; };
    if constexpr (How == SendForm::single) {
        return producer.try_send(item).match([](cc::ItemTaken) noexcept { return Answer::some(Item{1}); }, wait, stop);
    } else {
        ::fixy::FixedArray<Item, 2> const items{item, item + 1};
        ::fixy::View<Item const> rest{items.view()};
        return producer.try_send_batch(rest).match(
            [](std::size_t count) noexcept {
                return Answer::some(::fixy::narrow<Item>(count).expect("a batch has two items"));
            },
            wait, stop);
    }
}

// The producer sends items until the consumer is gone.  The lane takes each item that the
// consumer received and at most Cells more, and the end of the consumer is final.
template <SendForm How>
struct SendUntilGone final {
    template <Item Cells, Item Received, class Producer>
    static void run(model::Run run, Producer producer) noexcept {
        Item taken = 0;
        bool is_gone = false;
        while (!is_gone)
            send_once<How>(producer, taken)
                .match([&taken](Item count) noexcept { taken += count; }, [&is_gone]() noexcept { is_gone = true; });
        run.require(taken - Received <= Cells, "the lane took an item with no room for it");
        run.require(send_once<How>(producer, taken).is_none(), "a send after the end of the consumer found room");
        static_cast<void>(std::move(producer).close());
    }
};

// Takes that many items and closes.
template <class Consumer>
void take_and_close(model::Run run, Consumer consumer, Item count) noexcept {
    Item next = 0;
    auto const take = [run, &next](Item got) noexcept {
        run.require(got == next, "an item is lost or out of order");
        ++next;
    };
    while (next != count)
        consumer.try_receive(kNondet).match(
            take, [](cc::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; }, [](cc::StreamEnded) noexcept {});
    static_cast<void>(std::move(consumer).close());
}

// The consumer takes Received items and closes, while the producer still runs Produce.
template <class Produce, Item Cells, Item Received>
void run_a_consumer_that_closes(model::Run run) noexcept {
    using Shape = cc::MergeOf<Item, cc::LaneCells{Cells}, cc::LaneCount{1}>;
    with_merge<Shape>(
        Shape::producer_count::template constant<1>(), [run](auto&, auto consumer, auto producers) noexcept {
            auto producer = producers.take_last().expect("the channel has one producer");
            model::run_owning_threads(
                run,
                [run, own = std::move(producer)]() mutable noexcept {
                    Produce::template run<Cells, Received>(run, std::move(own));
                },
                [run, own = std::move(consumer)]() mutable noexcept { take_and_close(run, std::move(own), Received); });
            std::move(producers).expect_empty("the channel has one producer");
        });
}

// The case of one send of a Box that holds number.  A refusal must give the same Box back.
enum class Went : std::uint8_t {
    taken,
    full,
    gone,
};
template <class Producer>
[[nodiscard]] Went send_box(model::Run run, Producer& producer, Item number) noexcept {
    using Box = ::fixy::Box<Item>;
    auto const expect_back = [run, number](Box back) noexcept {
        run.require(*back == number, "a refusal gave a different Box back");
    };
    return producer.try_send(::fixy::mint_box<Item>(eff::testing::test().alloc, number))
        .match([](cc::ItemTaken) noexcept { return Went::taken; },
               [&expect_back](cc::GivenBack<cc::LaneFull, Box> back) noexcept {
                   expect_back(std::move(back).take_item());
                   CRUCIBLE_SPIN_PAUSE;
                   return Went::full;
               },
               [&expect_back](cc::GivenBack<cc::ConsumerGone, Box> back) noexcept {
                   expect_back(std::move(back).take_item());
                   return Went::gone;
               });
}

// A producer sends Boxes until the consumer is gone, and the consumer takes Received of them.
// Box k holds the number k in plain memory, which the producer wrote with no order.  The
// consumer, the taker of the rest and the producer each get the next numbers, so each Box has
// one holder at each time and none is lost.
template <Item Cells, Item Received>
void run_boxes(model::Run run) noexcept {
    using Box = ::fixy::Box<Item>;
    using Shape = cc::MergeOf<Box, cc::LaneCells{Cells}, cc::LaneCount{1}>;
    Item sent = 0;
    Item next_of_the_rest = Received;
    with_box_merge<Shape>(
        Shape::producer_count::template constant<1>(),
        [run, &next_of_the_rest](Box box) noexcept {
            run.require(*box == next_of_the_rest, "a Box of the rest is lost or out of order");
            ++next_of_the_rest;
        },
        [run, &sent](auto&, auto consumer, auto producers) noexcept {
            auto producer = producers.take_last().expect("the channel has one producer");
            model::run_owning_threads(
                run,
                [run, &sent, own = std::move(producer)]() mutable noexcept {
                    Went went = Went::taken;
                    while (went != Went::gone) {
                        went = send_box(run, own, sent);
                        if (went == Went::taken) ++sent;
                    }
                    run.require(send_box(run, own, sent) == Went::gone,
                                "a send of a Box after the end of the consumer found room");
                    static_cast<void>(std::move(own).close());
                },
                [run, own = std::move(consumer)]() mutable noexcept {
                    Item next = 0;
                    while (next != Received)
                        own.try_pop(kNondet).match(
                            [run, &next](Box box) noexcept {
                                run.require(*box == next, "a Box is lost or out of order");
                                ++next;
                            },
                            []() noexcept { CRUCIBLE_SPIN_PAUSE; });
                    static_cast<void>(std::move(own).close());
                });
            std::move(producers).expect_empty("the channel has one producer");
        });
    run.require(next_of_the_rest == sent, "a Box that the lane took reached nobody");
}

// Whether the producer notifies the count of the consumer after its close.
enum class AfterTheClose : std::uint8_t {
    notifies,
    is_silent,
};

// The consumer parks at once after an empty receive.  The producer notifies after its push.
template <AfterTheClose Then>
void run_a_parked_consumer(model::Run run) noexcept {
    using Shape = cc::MergeOf<Item, cc::LaneCells{1}, cc::LaneCount{1}>;
    using WaitCtx =
        eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
    with_merge<Shape>(Shape::producer_count::constant<1>(), [run](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the channel has one producer");
        cc::EventCount events{};
        model::run_owning_threads(
            run,
            [run, &events, own = std::move(producer)]() mutable noexcept {
                WaitCtx const ctx{eff::testing::bg()};
                run.require(own.try_push(0), "the lane has room");
                events.notify_all(ctx);
                static_cast<void>(std::move(own).close());
                if constexpr (Then == AfterTheClose::notifies) events.notify_all(ctx);
            },
            [run, &events, own = std::move(consumer)]() mutable noexcept {
                WaitCtx const ctx{eff::testing::bg()};
                Taken<1> taken{run};
                bool has_ended = false;
                while (!has_ended) {
                    own.template receive_waiting<cc::SpinFor<0_us>>(ctx, events, kNondet)
                        .match([&taken](Item item) noexcept { taken.take(item); },
                               [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
                }
                taken.expect_all(1);
                static_cast<void>(std::move(own).close());
            });
        std::move(producers).expect_empty("the channel has one producer");
    });
}

// How a consumer that looks before each receive learns the end of the stream.
enum class LookForm : std::uint8_t {
    looks,
    reads_the_end_first,
};

// Each producer sends one item and closes.  The consumer looks, and it receives only when an item
// waits.  So a look that says the end before the last item loses that item.
template <LookForm Form, std::uint32_t Producers>
void run_a_consumer_that_looks(model::Run run) noexcept {
    using Shape = cc::MergeOf<Item, cc::LaneCells{1}, cc::LaneCount{2}>;
    with_merge<Shape>(Shape::producer_count::template constant<Producers>(), [run](auto& channel, auto consumer,
                                                                                   auto producers) noexcept {
        auto receive = [run, &channel, own = std::move(consumer)]() mutable noexcept {
            std::uint32_t count = 0;
            bool has_ended = false;
            while (!has_ended) {
                if constexpr (Form == LookForm::reads_the_end_first) {
                    if (channel.has_ended()) break;
                }
                bool const is_waiting = own.look(kNondet).match([](cc::ItemWaits) noexcept { return true; },
                                                                [](cc::RingEmpty) noexcept {
                                                                    CRUCIBLE_SPIN_PAUSE;
                                                                    return false;
                                                                },
                                                                [&has_ended](cc::StreamEnded) noexcept {
                                                                    has_ended = true;
                                                                    return false;
                                                                });
                if (!is_waiting) continue;
                run.require(own.try_pop(kNondet).is_some(), "a look found an item that no receive gives");
                ++count;
            }
            run.require(count == Producers, "the stream ended before an item");
            static_cast<void>(std::move(own).close());
        };
        auto const send = [run](auto producer) noexcept {
            run.require(producer.try_push(1), "the lane has room");
            static_cast<void>(std::move(producer).close());
        };
        auto first = producers.take_last().expect("the channel has a producer");
        if constexpr (Producers == 1) {
            model::run_owning_threads(run, std::move(receive),
                                      [send, own = std::move(first)]() mutable noexcept { send(std::move(own)); });
        } else {
            auto second = producers.take_last().expect("the channel has two producers");
            model::run_owning_threads(
                run, std::move(receive), [send, own = std::move(first)]() mutable noexcept { send(std::move(own)); },
                [send, own = std::move(second)]() mutable noexcept { send(std::move(own)); });
        }
        std::move(producers).expect_empty("each producer has a thread");
    });
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(6)) {
        case 0:
            return run_one_producer<Receive::single, 1, 2>(run);
        case 1:
            return run_one_producer<Receive::batch, 2, 3>(run);
        case 2:
            return run_two_producers<Receive::single>(run);
        case 3:
            return run_a_consumer_that_closes<SendUntilGone<SendForm::single>, 1, 1>(run);
        case 4:
            return run_a_consumer_that_closes<SendUntilGone<SendForm::batch>, 2, 1>(run);
        default:
            return run_two_producers<Receive::batch>(run);
    }
}

}  // namespace

int main() {
    if (model::is_part_run("orders")) {
        // The acquire half of the step of the count has no use (the end of the stream of the
        // header).  Each other order of the channel is necessary.
        expect_orders("MergeChannel.h", "end_producer: read-modify-write acq_rel: release\n", run_each_program);
        return 0;
    }
    expect_success("one producer", run_one_producer<Receive::single, 1, 2>);
    expect_success("one producer with batches", run_one_producer<Receive::batch, 2, 3>);
    expect_success("two producers", run_two_producers<Receive::single>);
    expect_success("two producers with batches", run_two_producers<Receive::batch>);
    expect_success("a consumer that parks", run_a_parked_consumer<AfterTheClose::notifies>);
    expect_failure("a close with no notify", "no thread can take a step",
                   run_a_parked_consumer<AfterTheClose::is_silent>);
    expect_success("sends to a consumer that closes",
                   run_a_consumer_that_closes<SendUntilGone<SendForm::single>, 1, 1>);
    expect_success("sends to a consumer that takes nothing",
                   run_a_consumer_that_closes<SendUntilGone<SendForm::single>, 2, 0>);
    expect_success("batches to a consumer that closes",
                   run_a_consumer_that_closes<SendUntilGone<SendForm::batch>, 2, 1>);
    expect_success("Boxes to a consumer that closes", run_boxes<1, 1>);
    expect_success("Boxes to a consumer that takes nothing", run_boxes<2, 0>);
    expect_success("a consumer that looks at one producer", run_a_consumer_that_looks<LookForm::looks, 1>);
    expect_success("a consumer that looks at two producers", run_a_consumer_that_looks<LookForm::looks, 2>);
    expect_failure("a consumer that reads the end before the items", "the stream ended before an item",
                   run_a_consumer_that_looks<LookForm::reads_the_end_first, 1>);
    // A push does not tell a full lane from a consumer that is gone.
    expect_failure("a loop of pushes", "a spin waits for a store that no thread does",
                   run_a_consumer_that_closes<PushEachItem, 1, 1>);
    return 0;
}
