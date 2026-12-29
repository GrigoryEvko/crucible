// The end of the stream of a wire, of a pool and of a ring of lanes loses no item, in each
// execution of some small programs.
//
// A receive pops, reads the end after a pop with no item, and pops one more time after it saw the
// end.  A producer can push its last item after the first pop, and then it closes.  So a receive
// with no second pop would give StreamEnded while the item waits.  No test with real threads can
// force that order.  The search runs each order.
//
//   run_a_wire       one producer and one consumer
//   run_a_pool       one producer and one consumer, which each hold a share
//   run_the_lanes    a ring of lanes with two producers and one consumer
//   end_too_early    a consumer that reads the end and does not pop again, which the search must find

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
using Item = std::uint32_t;
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;
constexpr ::fixy::TextView kLost{"the stream ended before an item"};

struct StreamTag {};

// The sum of the items that receive takes from an end or a ring to the end of the stream.  The end is
// a parameter and no capture, because a linear value stays with its caller.
template <class From, class Receive>
[[nodiscard]] Item sum_to_the_end(From& from, Receive const& receive) noexcept {
    Item sum = 0;
    for (bool has_ended = false; !has_ended;)
        receive(from).match([&sum](Item item) noexcept { sum += item; },
                            [](cc::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                            [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    return sum;
}

// Sends 1 to count through the producer.
template <class Producer>
void send_each(Item count, Producer& producer) noexcept {
    for (Item item = 1; item <= count; ++item)
        while (!producer.try_push(item))
            CRUCIBLE_SPIN_PAUSE;
}

enum class Form : std::uint8_t {
    right,
    end_too_early,
};

// The items 1 to Count through a wire of two cells.
template <Form Receives, Item Count>
void run_a_wire(model::Run run) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, StreamTag>>();
    using Wire = cc::channel_t<Item, 2, decltype(root)>;
    auto [producer_token, consumer_token] =
        perm::mint_permission_split<Wire::producer_tag, Wire::consumer_tag>(std::move(root));
    Wire channel{};
    Item sum = 0;
    model::run_owning_threads(
        run,
        [&channel, token = std::move(producer_token)]() mutable noexcept {
            cc::with_producer(channel, std::move(token), [](auto producer) noexcept {
                send_each(Count, producer);
                std::move(producer).close();
            });
        },
        [&channel, &sum, token = std::move(consumer_token)]() mutable noexcept {
            sum = cc::with_consumer(channel, std::move(token), [](auto consumer) noexcept {
                Item const received = sum_to_the_end(consumer, [](auto& from) noexcept {
                    if constexpr (Receives == Form::right) {
                        return from.try_receive();
                    } else {
                        for (Item const item : from.try_pop())
                            return cc::Received<Item>{item};
                        if (from.is_closed()) return cc::Received<Item>{cc::StreamEnded{}};
                        return cc::Received<Item>{cc::RingEmpty{}};
                    }
                });
                ::foundation::linear::drop(std::move(consumer));
                return received;
            });
        });
    run.require(sum == Count * (Count + 1) / 2, kLost);
}

// The items 1 to Count through a pool of two cells.  A second consumer makes the search too large,
// because each lend steps through the table of the threads.
template <Item Count>
void run_a_pool(model::Run run) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, StreamTag>>();
    using Pool = cc::channel_t<Item, 2, decltype(root)>;
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    // The first lend of a process makes the table of its threads.  Two first lends at one time wait
    // with the counter of the core, which the search does not model.  So one lend comes before them.
    static_cast<void>(cc::with_consumer(channel, kNondet, [](auto /*consumer*/) noexcept {}));
    Item sum = 0;
    run.threads(
        [&channel]() noexcept {
            static_cast<void>(cc::with_producer(channel, kNondet, [](auto producer) noexcept {
                                  send_each(Count, producer);
                              }).expect("the channel lends a share while no root is out"));
        },
        [&channel, &sum]() noexcept {
            sum = cc::with_consumer(channel, kNondet, [](auto consumer) noexcept {
                      return sum_to_the_end(consumer, [](auto& from) noexcept { return from.try_receive(kNondet); });
                  }).expect("the channel lends a share while no root is out");
        });
    run.require(sum == Count * (Count + 1) / 2, kLost);
}

// The maker of the proofs of a ring of lanes.  Each program runs a side on one thread.
struct LanesOwner final {
    template <class Ring>
    [[nodiscard]] static typename Ring::LaneProof lane(typename Ring::lane_index lane) noexcept {
        return typename Ring::LaneProof{lane};
    }
    template <class Ring>
    [[nodiscard]] static typename Ring::ConsumerProof consumer() noexcept {
        return typename Ring::ConsumerProof{};
    }
};
using Lanes = cc::LaneRing<Item, 2, cc::LaneCount{2}, LanesOwner>;

// The items 1 to First through one lane, and the items 1 to Second through the other one.
template <Item First, Item Second>
void run_the_lanes(model::Run run) noexcept {
    Lanes ring{};
    Item sum = 0;
    auto const produce = [&ring](Lanes::lane_index lane, Item count) noexcept {
        Lanes::LaneProducer producer = ring.open_lane(LanesOwner::lane<Lanes>(lane));
        for (Item item = 1; item <= count; ++item)
            while (!ring.try_push(producer, item))
                CRUCIBLE_SPIN_PAUSE;
        ring.end_lane(std::move(producer));
    };
    run.threads([&]() noexcept { produce(Lanes::lane_index{::fixy::index<0>()}, First); },
                [&]() noexcept { produce(Lanes::lane_index{::fixy::index<1>()}, Second); },
                [&]() noexcept {
                    sum = sum_to_the_end(
                        ring, [](Lanes& from) noexcept { return from.try_receive(LanesOwner::consumer<Lanes>()); });
                });
    run.require(sum == First * (First + 1) / 2 + Second * (Second + 1) / 2, kLost);
}

}  // namespace

int main() {
    model::expect_success("a wire with one item", run_a_wire<Form::right, 1>);
    model::expect_success("a wire with three items", run_a_wire<Form::right, 3>);
    model::expect_failure("a wire whose consumer does not pop after the end", kLost,
                          run_a_wire<Form::end_too_early, 1>);
    model::expect_success("a pool with one item", run_a_pool<1>);
    model::expect_success("two lanes with one item each", run_the_lanes<1, 1>);
    model::expect_success("two lanes with two items and one item", run_the_lanes<2, 1>);
    return 0;
}
