// The wait of the consumer handle of fixy/concurrent/PermissionedChannel.h:
// receive_waiting waits by its policy while the channel is empty and open,
// and it gives each item in order and then the end.  The producers push on
// threads of their own with a random delay of a Philox stream, and they
// notify the event count after each push and after their close.  Each
// producer runs beside the consumer through run_beside of fixy/os/ThreadTasks.h,
// and the consumer receives on the calling thread.  A lost wake leaves the consumer
// parked, and the test then fails at the timeout of the test preset.  A lanes
// channel gives the same stream under the schedule of each seed: the order of
// its lanes.  The wait of the producer handle, push_waiting, waits by its
// policy while the channel is full, on a room count that a slow consumer
// notifies after each receive.  Each producer of the other tests also pushes
// with push_waiting, on the room count of its lane, so a producer whose
// consumer has no core parks and frees its core.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include "../foundation/philox_stream.h"

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

using ParkAtOnce = cc::SpinThenPark<0>;
using SpinFirst = cc::SpinThenPark<2000>;
using Item = std::uint64_t;

struct WireTag {};
struct MergeTag {};
struct LanesTag {};

constexpr std::uint64_t kItems = 4000;

// A delay of the producer: short for most items and long for some, so the
// consumer parks after its budget.
void delay(::crucible::test::PhiloxStream& delays) noexcept {
    std::uint64_t const draw = delays.below(100);
    std::uint64_t const turns = draw < 90 ? delays.below(200) : 2000 + delays.below(10000);
    for (std::uint64_t turn = 0; turn < turns; ++turn) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The gate: a hot context takes Spin through the handle and no policy that
// parks.
template <class Handle, class Policy, class Ctx>
concept CanReceiveWaiting = requires(Handle& handle, Ctx const& ctx, cc::EventCount& events) {
    handle.template receive_waiting<Policy>(ctx, events);
};

// The lane of a producer: the low bit of each item, and the stream of its
// delays.
enum class Lane : std::uint8_t {
    first = 0,
    second = 1,
};

// The room counts of the producers, one for each lane.  The consumer notifies
// the room of the lane of each item that it receives.  A merge gives each
// producer a lane of its own, so a wake of one room count for both producers
// could reach a producer whose lane is still full.
using LaneRooms = cc::EventCountRow<2>;

// The room count of a lane.
[[nodiscard]] cc::EventCount& room_of(LaneRooms& rooms, Lane lane) noexcept {
    return rooms.at(::fixy::Index<2>::check(static_cast<std::size_t>(lane)).expect("a lane is below two"));
}

// The body of a producer of kItems items.  The body owns the handle, pushes
// each item with push_waiting on the room of its lane, notifies after each
// push, and closes the stream at its end.  The item is its count shifted left
// by one, with the bit of the lane.  It takes the context of the call of
// run_beside.
template <class Producer>
[[nodiscard]] auto make_producer(cc::EventCount& events, LaneRooms& rooms, Producer&& producer, Lane lane,
                                 std::uint64_t seed) noexcept {
    return [&events, &rooms, lane, seed, handle = std::move(producer)](auto const& ctx) mutable noexcept {
        auto const lane_bit = static_cast<Item>(lane);
        ::crucible::test::PhiloxStream delays{seed + lane_bit};
        cc::EventCount& room = room_of(rooms, lane);
        for (Item item = 0; item < kItems; ++item) {
            delay(delays);
            cc::push_waiting<SpinFirst>(ctx, handle, room, (item << 1) | lane_bit);
            events.notify_one(ctx);
        }
        std::move(handle).close();
        events.notify_one(ctx);
    };
}

// The result of the consumer of a test.  is_in_turn holds while each item
// equals its place in the stream: the order of two lanes that take turns.
struct Received {
    std::uint64_t count = 0;
    bool is_ordered = true;
    bool is_in_turn = true;
};

// Receives until the end of the stream, with the tag of each pop, and checks
// the order of each lane and the turn of the lanes.  After each item it
// notifies the room of the lane of the item.
template <class Policy, class Consumer, typename... PopTag>
[[nodiscard]] Received receive_each(::fixy::BgLoadCtx const& ctx, cc::EventCount& events, LaneRooms& rooms,
                                    Consumer& consumer, PopTag... tag) noexcept {
    Received result{};
    ::fixy::FixedArray<Item, 2> next{};
    bool is_open = true;
    while (is_open) {
        ::fixy::OneOf<Item, cc::StreamEnded> got = consumer.template receive_waiting<Policy>(ctx, events, tag...);
        if (got.is<cc::StreamEnded>()) {
            is_open = false;
            continue;
        }
        Item const value = std::move(got).expect<Item>("the test above found an item");
        ::fixy::Index<2> const lane = ::fixy::Index<2>::check(value & 1).expect("a lane bit is below two");
        rooms.at(lane).notify_one(ctx);
        Item const expected = next.at(lane);
        result.is_ordered = result.is_ordered && (value >> 1) == expected;
        result.is_in_turn = result.is_in_turn && value == result.count;
        next.set(lane, next.at(lane) + 1);
        ++result.count;
    }
    return result;
}

// Ends the test when the producer door of a merge or of a lanes channel lent
// no producer.  No root is out of the pool in these tests.  The door of a
// lanes channel gives the token back in its refusal, and the token ends with
// the process.
template <class Lent>
void expect_lent(Lent lent) noexcept {
    static_cast<void>(std::move(lent).expect("the pool lends a producer while its root is in the pool"));
}

// A wire of 8 cells: one producer, one consumer, each item in order, then the
// end of the stream.
template <class Policy>
void expect_each_item_then_the_end_of_a_wire(::fixy::BgLoadCtx const& ctx, std::uint64_t seed) {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = cc::channel_t<Item, 8, decltype(root)>;
    Wire channel{};
    cc::EventCount events{};
    LaneRooms rooms{};
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<Wire::producer_tag, Wire::consumer_tag>(std::move(root));
    cc::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                  [&ctx, &events, &rooms, seed](auto producer, auto consumer) noexcept {
                      static_assert(CanReceiveWaiting<decltype(consumer), cc::Spin, ::fixy::HotFgCtx>);
                      static_assert(!CanReceiveWaiting<decltype(consumer), ParkAtOnce, ::fixy::HotFgCtx>);
                      static_assert(CanReceiveWaiting<decltype(consumer), ParkAtOnce, ::fixy::BgLoadCtx>);
                      auto values = ::fixy::thread::run_beside(
                                        ctx, ::fixy::thread::ThreadOptions{},
                                        make_producer(events, rooms, std::move(producer), Lane::first, seed),
                                        [&ctx, &events, &rooms, owned = std::move(consumer)]() mutable noexcept {
                                            Received const got = receive_each<Policy>(ctx, events, rooms, owned);
                                            ::foundation::linear::drop(std::move(owned));
                                            return got;
                                        })
                                        .expect("the thread door starts a producer");
                      Received const received = values.at(::fixy::index<1>());
                      CRUCIBLE_FATAL_INVARIANT(received.is_ordered);
                      CRUCIBLE_FATAL_INVARIANT(received.count == kItems);
                  });
}

// Receives each item of a merge or of two lanes beside the second producer,
// which runs through run_beside, and ends the consumer end.  The pack holds
// the tag of Nondet for a merge and no value for lanes.
template <class Consumer, class Producer, typename... PopTag>
[[nodiscard]] Received receive_beside(::fixy::BgLoadCtx const& ctx, cc::EventCount& events, LaneRooms& rooms,
                                      Consumer&& consumer, Producer&& producer, PopTag... tag) noexcept {
    auto values =
        ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(producer),
                                   [&ctx, &events, &rooms, receiving = std::move(consumer), tag...]() mutable noexcept {
                                       Received const got =
                                           receive_each<ParkAtOnce>(ctx, events, rooms, receiving, tag...);
                                       ::foundation::linear::drop(std::move(receiving));
                                       return got;
                                   })
            .expect("the thread door starts the second producer");
    return values.at(::fixy::index<1>());
}

// The continuation of the first producer: it owns the consumer end and the
// second producer, and it receives beside the second producer.
template <class Consumer, class Producer, typename... PopTag>
[[nodiscard]] auto make_receive_beside(::fixy::BgLoadCtx const& ctx, cc::EventCount& events, LaneRooms& rooms,
                                       Consumer&& consumer, Producer&& producer, PopTag... tag) noexcept {
    return
        [&ctx, &events, &rooms, owned = std::move(consumer), second = std::move(producer), tag...]() mutable noexcept {
            return receive_beside(ctx, events, rooms, std::move(owned), std::move(second), tag...);
        };
}

// The gate of the wait of a push: a hot context takes Spin and no policy that
// parks.
template <class Handle, class Policy, class Ctx>
concept CanPushWaiting = requires(Handle& handle, Ctx const& ctx, cc::EventCount& room, Item const& item) {
    cc::push_waiting<Policy>(ctx, handle, room, item);
};

// A wire of 4 cells with a slow consumer: the producer waits for room with
// push_waiting, on the room count that the consumer notifies after each
// receive.  Each item comes in order, and then the end.  A lost wake of the
// producer leaves it parked, and the test then fails at the timeout of the
// test preset.
template <class Policy>
void expect_each_item_through_a_full_wire(::fixy::BgLoadCtx const& ctx, std::uint64_t seed) {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = cc::channel_t<Item, 4, decltype(root)>;
    Wire channel{};
    cc::EventCount items{};
    cc::EventCount room{};
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<Wire::producer_tag, Wire::consumer_tag>(std::move(root));
    cc::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                  [&ctx, &items, &room, seed](auto producer, auto consumer) noexcept {
                      static_assert(CanPushWaiting<decltype(producer), cc::Spin, ::fixy::HotFgCtx>);
                      static_assert(!CanPushWaiting<decltype(producer), ParkAtOnce, ::fixy::HotFgCtx>);
                      static_assert(CanPushWaiting<decltype(producer), ParkAtOnce, ::fixy::BgLoadCtx>);
                      auto push_each = [&items, &room, handle = std::move(producer)](auto const& bg) mutable noexcept {
                          for (Item item = 0; item < kItems; ++item) {
                              cc::push_waiting<Policy>(bg, handle, room, item);
                              items.notify_one(bg);
                          }
                          std::move(handle).close();
                          items.notify_one(bg);
                      };
                      auto values = ::fixy::thread::run_beside(
                                        ctx, ::fixy::thread::ThreadOptions{}, std::move(push_each),
                                        [&ctx, &items, &room, seed, owned = std::move(consumer)]() mutable noexcept {
                                            ::crucible::test::PhiloxStream delays{seed};
                                            Received result{};
                                            for (;;) {
                                                ::fixy::OneOf<Item, cc::StreamEnded> got =
                                                    owned.template receive_waiting<Policy>(ctx, items);
                                                room.notify_one(ctx);
                                                if (got.template is<cc::StreamEnded>()) break;
                                                result.is_ordered = result.is_ordered
                                                                 && std::move(got).template expect<Item>(
                                                                        "the test above found an item")
                                                                        == result.count;
                                                ++result.count;
                                                delay(delays);
                                            }
                                            ::foundation::linear::drop(std::move(owned));
                                            return result;
                                        })
                                        .expect("the thread door starts a producer");
                      Received const received = values.at(::fixy::index<1>());
                      CRUCIBLE_FATAL_INVARIANT(received.is_ordered);
                      CRUCIBLE_FATAL_INVARIANT(received.count == kItems);
                  });
}

// A merge of two lanes of 8 cells: two producers, one consumer, each item of
// each producer in the order of that producer, then the end when both
// producers closed.  Both producers open the channel before their threads
// start, so the channel closes only after the second close.
void expect_each_item_then_the_end_of_a_merge(::fixy::BgLoadCtx const& ctx, std::uint64_t seed) {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::merge, MergeTag>>();
    using Merge = cc::channel_t<Item, 8, decltype(root), cc::LaneCount{2}>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Merge::producer_tag, Merge::consumer_tag>(std::move(root));
    Merge channel{std::move(producer_root)};
    cc::EventCount events{};
    LaneRooms rooms{};
    eff::cap::Nondet const merge = eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx);
    // The frame of each producer opens in the frame of the one before it, and
    // the innermost body takes the consumer and the first producer by move.
    cc::with_consumer(
        channel, std::move(consumer_perm), [&ctx, &channel, &events, &rooms, merge, seed](auto consumer) noexcept {
            expect_lent(cc::with_producer(
                channel, merge,
                [&ctx, &channel, &events, &rooms, merge, seed,
                 consumer = std::move(consumer)](auto first_producer) mutable noexcept {
                    expect_lent(cc::with_producer(
                        channel, merge,
                        [&ctx, &events, &rooms, merge, seed, consumer = std::move(consumer),
                         first_producer = std::move(first_producer)](auto second_producer) mutable noexcept {
                            auto receive_beside_second = make_receive_beside(
                                ctx, events, rooms, std::move(consumer),
                                make_producer(events, rooms, std::move(second_producer), Lane::second, seed), merge);
                            auto values =
                                ::fixy::thread::run_beside(
                                    ctx, ::fixy::thread::ThreadOptions{},
                                    make_producer(events, rooms, std::move(first_producer), Lane::first, seed),
                                    std::move(receive_beside_second))
                                    .expect("the thread door starts the first producer");
                            Received const received = values.at(::fixy::index<1>());
                            CRUCIBLE_FATAL_INVARIANT(received.is_ordered);
                            CRUCIBLE_FATAL_INVARIANT(received.count == 2 * kItems);
                        }));
                }));
        });
}

// A lanes channel of two lanes of 8 cells: the producer of each lane on a
// thread of its own, with the delays of its seed.  The producer of a lane
// pushes its count shifted left by one, with the bit of the lane, and the
// lanes take turns.  So under each schedule the merged stream is 0, 1, 2 and
// on, and then the end.  The pops take no tag of Nondet.
void expect_the_turn_of_two_lanes(::fixy::BgLoadCtx const& ctx, std::uint64_t seed) {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, LanesTag>>();
    using TwoLanes = cc::channel_t<Item, 8, decltype(root), cc::LaneCount{2}>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<TwoLanes::producer_tag, TwoLanes::consumer_tag>(std::move(root));
    auto parts = cc::mint_lanes_channel<TwoLanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first_token, second_token] = parts.take_lanes().expect("the first take gives the first set");
    cc::EventCount events{};
    LaneRooms rooms{};
    // The lend of a lane reads the schedule, so it takes the tag of Nondet.
    eff::cap::Nondet const lend = eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx);
    // The frame of each producer opens in the frame of the one before it, and
    // the innermost body takes the consumer and the first producer by move.
    cc::with_consumer(
        channel, std::move(consumer_perm),
        [&ctx, &events, &rooms, lend, seed, first_token = std::move(first_token),
         second_token = std::move(second_token)](auto consumer) mutable noexcept {
            static_assert(CanReceiveWaiting<decltype(consumer), ParkAtOnce, ::fixy::BgLoadCtx>);
            expect_lent(cc::with_producer(
                lend, std::move(first_token),
                [&ctx, &events, &rooms, lend, seed, second_token = std::move(second_token),
                 consumer = std::move(consumer)](auto first_producer) mutable noexcept {
                    expect_lent(cc::with_producer(
                        lend, std::move(second_token),
                        [&ctx, &events, &rooms, seed, consumer = std::move(consumer),
                         first_producer = std::move(first_producer)](auto second_producer) mutable noexcept {
                            auto receive_beside_second = make_receive_beside(
                                ctx, events, rooms, std::move(consumer),
                                make_producer(events, rooms, std::move(second_producer), Lane::second, seed));
                            auto values =
                                ::fixy::thread::run_beside(
                                    ctx, ::fixy::thread::ThreadOptions{},
                                    make_producer(events, rooms, std::move(first_producer), Lane::first, seed),
                                    std::move(receive_beside_second))
                                    .expect("the thread door starts the first producer");
                            Received const received = values.at(::fixy::index<1>());
                            CRUCIBLE_FATAL_INVARIANT(received.is_ordered);
                            CRUCIBLE_FATAL_INVARIANT(received.is_in_turn);
                            CRUCIBLE_FATAL_INVARIANT(received.count == 2 * kItems);
                        }));
                }));
        });
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    expect_each_item_then_the_end_of_a_wire<ParkAtOnce>(ctx, 11);
    expect_each_item_then_the_end_of_a_wire<SpinFirst>(ctx, 12);
    expect_each_item_then_the_end_of_a_wire<cc::Spin>(ctx, 13);
    expect_each_item_through_a_full_wire<ParkAtOnce>(ctx, 14);
    expect_each_item_through_a_full_wire<SpinFirst>(ctx, 15);
    expect_each_item_then_the_end_of_a_merge(ctx, 21);
    // Each seed gives the threads another schedule, and each gives one stream.
    for (std::uint64_t seed = 31; seed < 35; ++seed) {
        expect_the_turn_of_two_lanes(ctx, seed);
    }
    return 0;
}
