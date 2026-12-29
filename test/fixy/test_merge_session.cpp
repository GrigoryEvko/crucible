// Tests of a session over the ends of a merge channel (the exit of a merge channel of fixy/channels/
// SubstrateSessionBridge.h).
//
//   ask_the_table        The table of the poles gives each answer of a write and of a look, with no
//                        wait of a session.  An answer other than taken leaves the item as it was.
//   run_to_the_exit      Two producers send in turn and take their exit.  The consumer takes its exit
//                        after the last item, and each end comes back for its close.
//   look_into_each_lane  One of four producers sends, and each producer has its exit before the first
//                        look.  So a look that leaves a lane out takes the exit too early.
//   leave_early          A producer leaves between its Select and its Send, and the consumer sees no
//                        half of an item.
//   find_no_receiver     The consumer leaves first.  A send into a full lane then gives the producer
//                        and the item back.
//   feed_from_a_stage    An endpoint and a stage take the producer of a merge channel.
//
// test_merge_session_race runs the producers on threads of their own.
// Each run asks for the EndProof of each end, because the mint ends the process when an end is lost.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/channels/Endpoint.h>
#include <fixy/channels/StageEndpointBridge.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/session/Handle.h>

#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <type_traits>
#include <utility>

#include "merge_session_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace ch = ::fixy::channels;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
namespace s = ::fixy::session;
using ::merge_session_rig::Item;
using ::merge_session_rig::kAlloc;
using ::merge_session_rig::kTest;
using ::merge_session_rig::open_receiver;
using ::merge_session_rig::open_sender;
using ::merge_session_rig::receive_each;
using ::merge_session_rig::send_each;
using ::merge_session_rig::send_one;

void ask_the_table() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{2}, c::LaneCount{1}>;
    static_cast<void>(c::mint_merge<Shape>(
        kAlloc, Shape::producer_count::constant<1>(), [](auto&, auto consumer, auto producers) noexcept {
            auto producer = producers.take_last().expect("the list holds one producer");
            using Sender = s::pole_table_t<decltype(producer)>;
            using Receiver = s::pole_table_t<decltype(consumer)>;
            Item item = 3;
            auto const write = [&item](auto& pole) noexcept { return Sender::write_or_gone(kTest, pole, item); };
            // The ring is empty and a producer lives, so there is no word yet.
            CRUCIBLE_TEST_ASSERT(kTest, Receiver::read_word(kTest, consumer).is_none());
            CRUCIBLE_TEST_ASSERT(kTest, write(producer) == s::PoleWrite::taken);
            CRUCIBLE_TEST_ASSERT(kTest, Receiver::read_word(kTest, consumer).is_some());
            CRUCIBLE_TEST_ASSERT(kTest, write(producer) == s::PoleWrite::taken);
            CRUCIBLE_TEST_ASSERT(kTest, write(producer) == s::PoleWrite::full && item == 3);
            static_cast<void>(std::move(consumer).close());
            CRUCIBLE_TEST_ASSERT(kTest, write(producer) == s::PoleWrite::gone && item == 3);
            static_cast<void>(std::move(producer).close());
            std::move(producers).expect_empty("the list held one producer");
        }));
}

void run_to_the_exit() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{2}>;
    Item sum = 0;
    static_cast<void>(c::mint_merge<Shape>(
        kAlloc, Shape::producer_count::constant<2>(), [&sum](auto&, auto consumer, auto producers) noexcept {
            auto first = open_sender(kTest, producers.take_last().expect("the list holds two producers"));
            auto second = open_sender(kTest, producers.take_last().expect("the list holds two producers"));
            auto first_after = send_one(kTest, send_one(kTest, std::move(first), 1), 2);
            static_cast<void>(send_one(kTest, std::move(second), 4).template select<1>(kTest).close().close());
            // The consumer cannot take its exit before this one.
            static_cast<void>(std::move(first_after).template select<1>(kTest).close().close());
            static_cast<void>(receive_each(kTest, std::move(consumer), [&sum](Item item) noexcept { sum += item; }));
            std::move(producers).expect_empty("the list held two producers");
        }));
    CRUCIBLE_TEST_ASSERT(kTest, sum == 7);
}

void look_into_each_lane() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{4}>;
    for (Item const sending : ::fixy::FixedArray<Item, 4>{0, 1, 2, 3}) {
        Item sum = 0;
        static_cast<void>(c::mint_merge<Shape>(
            kAlloc, Shape::producer_count::constant<4>(),
            [&sum, sending](auto&, auto consumer, auto producers) noexcept {
                for (Item place = 0; place < 4; ++place)
                    static_cast<void>(send_each(kTest, producers.take_last().expect("the list holds four producers"), 7,
                                                place == sending ? 1 : 0));
                static_cast<void>(
                    receive_each(kTest, std::move(consumer), [&sum](Item item) noexcept { sum += item; }));
                std::move(producers).expect_empty("the list held four producers");
            }));
        CRUCIBLE_TEST_ASSERT(kTest, sum == 7);
    }
}

void leave_early() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{1}>;
    Item sum = 0;
    static_cast<void>(c::mint_merge<Shape>(
        kAlloc, Shape::producer_count::constant<1>(), [&sum](auto&, auto consumer, auto producers) noexcept {
            auto sender = open_sender(kTest, producers.take_last().expect("the list holds one producer"));
            auto at_send = send_one(kTest, std::move(sender), 5).template select<0>(kTest);
            static_cast<void>(std::move(at_send).detach_with_resource(s::detach_reason::AsyncCancellation{}).close());
            static_cast<void>(receive_each(kTest, std::move(consumer), [&sum](Item item) noexcept { sum += item; }));
            std::move(producers).expect_empty("the list held one producer");
        }));
    CRUCIBLE_TEST_ASSERT(kTest, sum == 5);
}

void find_no_receiver() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{2}, c::LaneCount{1}>;
    Item untaken = 0;
    static_cast<void>(c::mint_merge<Shape>(
        kAlloc, Shape::producer_count::constant<1>(), [&untaken](auto&, auto consumer, auto producers) noexcept {
            auto producer = producers.take_last().expect("the list holds one producer");
            using Pole = decltype(producer);
            auto receiver = open_receiver(kTest, std::move(consumer));
            static_cast<void>(std::move(receiver).detach_with_resource(s::detach_reason::AsyncCancellation{}).close());
            // The lane still takes two items.  Nobody receives them.
            auto full = send_one(kTest, send_one(kTest, open_sender(kTest, std::move(producer)), 7), 8);
            using Head = decltype(full);
            std::move(full).template select<0>(kTest).send(kTest, 9).match(
                [](Head) noexcept { ::fixy::fatal("a full lane took an item"); },
                [&untaken](::fixy::Record<Pole, Item> left) noexcept {
                    auto [pole, item] = std::move(left);
                    static_cast<void>(std::move(pole).close());
                    untaken = item;
                });
            std::move(producers).expect_empty("the list held one producer");
        }));
    CRUCIBLE_TEST_ASSERT(kTest, untaken == 9);
}

// Adds 100 to each item of the input, and closes the producer of its output.
template <class In, class Out>
void add_a_hundred(In&& in, Out&& out) noexcept {
    for (::fixy::Option<Item> item = in.try_pop(); item.is_some(); item = in.try_pop())
        CRUCIBLE_TEST_ASSERT(kTest, out.try_push(item.take().expect("the test above found an item") + 100));
    ::foundation::linear::drop(std::move(in));
    static_cast<void>(std::move(out).close());
}

struct StageTag {};

void feed_from_a_stage() noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{2}>;
    auto const ctx = eff::testing::foreground();
    auto root = perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::wire, StageTag>>();
    using Wire = c::channel_t<Item, 8, decltype(root)>;
    auto [feeder_token, stage_token] =
        perm::mint_permission_split<Wire::producer_tag, Wire::consumer_tag>(std::move(root));
    Wire wire{};
    c::with_producer(wire, std::move(feeder_token), [](auto feeder) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, feeder.try_push(1) && feeder.try_push(2));
        std::move(feeder).close();
    });
    Item const sum = c::with_consumer(wire, std::move(stage_token), [&ctx](auto in) noexcept {
        return c::mint_merge<Shape>(
            kAlloc, Shape::producer_count::constant<2>(),
            [&ctx, own_in = std::move(in)](auto& channel, auto consumer, auto producers) mutable noexcept {
                using Merge = std::remove_cvref_t<decltype(channel)>;
                auto out = producers.take_last().expect("the list holds two producers");
                auto beside = producers.take_last().expect("the list holds two producers");
                auto stage = ch::mint_stage_from_endpoints<&add_a_hundred<decltype(own_in), decltype(out)>>(
                    ctx, ch::mint_endpoint<Wire, ch::Direction::Consumer>(ctx, std::move(own_in)),
                    ch::mint_endpoint<Merge, ch::Direction::Producer>(ctx, std::move(out)));
                std::move(stage).run();
                // An endpoint gives the session of its end.
                auto endpoint = ch::mint_endpoint<Merge, ch::Direction::Producer>(kTest, std::move(beside));
                static_assert(std::is_void_v<typename decltype(endpoint)::user_tag>);
                static_cast<void>(send_one(kTest, std::move(endpoint).into_session(), 1000)
                                      .template select<1>(kTest)
                                      .close()
                                      .close());
                Item total = 0;
                static_cast<void>(
                    receive_each(kTest, std::move(consumer), [&total](Item item) noexcept { total += item; }));
                std::move(producers).expect_empty("the list held two producers");
                return total;
            });
    });
    CRUCIBLE_TEST_ASSERT(kTest, sum == 1203);
}

}  // namespace

int main() {
    ask_the_table();
    run_to_the_exit();
    look_into_each_lane();
    leave_early();
    find_no_receiver();
    feed_from_a_stage();
    ::fixy::check::pass(kTest, "test_merge_session: PASSED\n");
    return 0;
}
