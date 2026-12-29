// Tests of a session over the ends of a merge channel (the exit of a merge channel of fixy/channels/
// SubstrateSessionBridge.h).
//
//   run_to_the_exit      Two producers send in turn and take their exit.  The consumer takes its exit
//                        after the last item, and each end comes back for its close.
//   look_into_each_lane  One of four producers sends, and each producer has its exit before the first
//                        look.  So a look that leaves a lane out takes the exit too early.
//   leave_early          A producer leaves between its Select and its Send, and the consumer sees no
//                        half of an item.
//   find_no_receiver     The consumer leaves first.  A send into a full lane then gives the producer
//                        and the item back.
//   race_to_the_exit     Each producer runs its session on a thread of its own.
//   race_the_joins       Each thread owns a pool and lets producers join in turn, each with a session.
//   feed_from_a_stage    An endpoint and a stage take the producer of a merge channel.
//
// Each run asks for the EndProof of each end, because the mint ends the process when an end is lost.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/channels/Endpoint.h>
#include <fixy/channels/StageEndpointBridge.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/ProducerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/session/Handle.h>

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace ch = ::fixy::channels;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
namespace s = ::fixy::session;
using ::slot_rig::WorkerCtx;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::Alloc kAlloc = eff::testing::test().alloc;
using Item = std::uint32_t;

template <class Ctx, class Pole>
[[nodiscard]] auto open_sender(Ctx const& ctx, Pole pole) noexcept {
    return ch::mint_substrate_session<typename Pole::channel_type, ch::Direction::Producer>(ctx, std::move(pole));
}
template <class Ctx, class Pole>
[[nodiscard]] auto open_receiver(Ctx const& ctx, Pole pole) noexcept {
    return ch::mint_substrate_session<typename Pole::channel_type, ch::Direction::Consumer>(ctx, std::move(pole));
}

// Sends one item, while the consumer receives, and gives the session at its next choice.
template <class Ctx, class Head>
[[nodiscard]] Head send_one(Ctx const& ctx, Head at_choice, Item item) noexcept {
    return std::move(at_choice).template select<0>(ctx).send(ctx, item).template expect<Head>(
        "the consumer receives to its exit");
}

// Sends each item of first to first + count - 1 over a producer, and gives the proof of its close.
template <class Ctx, class Pole>
[[nodiscard]] auto send_each(Ctx const& ctx, Pole pole, Item first, Item count) noexcept {
    auto head = open_sender(ctx, std::move(pole));
    ::fixy::Option<decltype(head)> at_choice = ::fixy::some(std::move(head));
    for (Item item = first; item < first + count; ++item)
        at_choice.fill(send_one(ctx, at_choice.take().expect("the loop holds the session"), item));
    return at_choice.take().expect("the loop holds the session").template select<1>(ctx).close().close();
}

// Receives to the exit and calls take with each item.  It gives the proof of the close of the consumer.
template <class Ctx, class Pole, class Take>
[[nodiscard]] auto receive_each(Ctx const& ctx, Pole pole, Take const& take) noexcept {
    auto head = open_receiver(ctx, std::move(pole));
    using Head = decltype(head);
    using Step = ::fixy::OneOf<Head, Pole>;
    ::fixy::Option<Head> at_choice = ::fixy::some(std::move(head));
    for (;;) {
        Step step = at_choice.take()
                        .expect("the loop holds the session")
                        .branch(ctx, [&ctx, &take](auto branch) noexcept -> Step {
                            if constexpr (std::same_as<typename decltype(branch)::protocol, s::End>) {
                                return std::move(branch).close();
                            } else {
                                auto [item, next] = std::move(branch).recv(ctx);
                                take(item);
                                return std::move(next);
                            }
                        });
        if (step.template is<Pole>())
            return std::move(step).template expect<Pole>("the test above found the consumer").close();
        at_choice.fill(std::move(step).template expect<Head>("the test above found a next choice"));
    }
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

// Counts the items of a race, and whether those of each producer come in their order.  An item holds
// its producer above kItemsEach and its place below.
constexpr Item kItemsEach = 200;
constexpr std::size_t kMostSenders = 64;
class Arrivals final {
    ::fixy::FixedArray<Item, kMostSenders> next_{};
    Item count_ = 0;

public:
    void take(Item item) noexcept {
        auto const sender = ::fixy::Index<kMostSenders>::check(item / kItemsEach).expect("an item names its sender");
        CRUCIBLE_TEST_ASSERT(kTest, item % kItemsEach == next_.at(sender));
        next_.set(sender, next_.at(sender) + 1);
        ++count_;
    }
    [[nodiscard]] Item count() const noexcept { return count_; }
};

// The body of the consumer of a race.
template <class Consumer>
[[nodiscard]] Item count_to_the_exit(WorkerCtx const& ctx, Consumer consumer) noexcept {
    Arrivals arrivals{};
    static_cast<void>(receive_each(ctx, std::move(consumer), [&arrivals](Item item) noexcept { arrivals.take(item); }));
    return arrivals.count();
}

void race_to_the_exit(std::uint32_t senders) noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{15}>;
    WorkerCtx const ctx{eff::testing::bg()};
    Item const count = c::mint_merge<Shape>(
        kAlloc, Shape::producer_count::check(senders).expect("the race has 1 to 15 senders"),
        [&ctx](auto&, auto consumer, auto producers) noexcept {
            auto const send = [](::fixy::thread::BesideIndex index, auto producer, auto const& own_ctx) noexcept {
                return send_each(own_ctx, std::move(producer), index.raw() * kItemsEach, kItemsEach);
            };
            auto receive = [&ctx, own = std::move(consumer)]() mutable noexcept {
                return count_to_the_exit(ctx, std::move(own));
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(producers), send,
                                                     std::move(receive))
                .match([](Item received) noexcept { return received; },
                       [](auto /*refusal*/) noexcept -> Item { ::fixy::fatal("the door starts each sender"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, count == senders * kItemsEach);
}

// Four threads own a pool each and let eight producers join in turn, through two lanes.
void race_the_joins() noexcept {
    using Shape = c::Late<c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{8}>>;
    constexpr std::size_t kThreads = 4;
    constexpr Item kJoins = 8;
    WorkerCtx const ctx{eff::testing::bg()};
    constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;
    Item const count = c::mint_merge<Shape>(
        kAlloc, Shape::producer_count::constant<0, 2>(),
        [&ctx](auto&, auto consumer, auto producers, auto pool) noexcept {
            std::move(producers).expect_empty("the channel starts with no producer");
            ::fixy::FixedList<std::remove_cvref_t<decltype(pool.split())>, kThreads> pools{};
            for (std::size_t thread = 0; thread < kThreads; ++thread)
                static_cast<void>(pools.append(pool.split()).expect("the list has a place for each thread"));
            static_cast<void>(std::move(pool).close());
            auto const join = [](::fixy::thread::BesideIndex index, auto own_pool, auto const& own_ctx) noexcept {
                for (Item joined = 0; joined < kJoins;) {
                    own_pool.open(kNondet).match(
                        [&own_ctx, &joined, index](auto producer) noexcept {
                            Item const sender = index.raw() * kJoins + joined;
                            static_cast<void>(send_each(own_ctx, std::move(producer), sender * kItemsEach, kItemsEach));
                            ++joined;
                        },
                        []() noexcept { CRUCIBLE_SPIN_PAUSE; });
                }
                return std::move(own_pool).close();
            };
            auto receive = [&ctx, own = std::move(consumer)]() mutable noexcept {
                return count_to_the_exit(ctx, std::move(own));
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(pools), join,
                                                     std::move(receive))
                .match([](Item received) noexcept { return received; },
                       [](auto /*refusal*/) noexcept -> Item { ::fixy::fatal("the door starts each thread"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, count == kThreads * kJoins * kItemsEach);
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
    run_to_the_exit();
    look_into_each_lane();
    leave_early();
    find_no_receiver();
    feed_from_a_stage();
    ::fixy::check::pass(kTest, "  each end of a merge channel comes back from its session\n");
    for (std::uint32_t round = 0; round < 20; ++round) {
        for (std::uint32_t const senders : ::fixy::FixedArray<std::uint32_t, 3>{1, 3, 15})
            race_to_the_exit(senders);
        race_the_joins();
    }
    ::fixy::check::pass(kTest, "test_merge_session: PASSED\n");
    return 0;
}
