// Tests of the broadcast channel of fixy/concurrent/BroadcastChannel.h.
//
//   walk_the_channel   Each consumer gets each item.  A slow consumer stops the producer, its
//                      close frees the room, and the stream ends after the last item.
//   walk_the_sends     A send into a ring with room, into a full one, and after the close of each
//                      consumer, alone and in a batch.
//   mint_at_one_site   One call site gives several channels in turn.  Each one starts empty.
//   lose_an_end        The producer or one of two consumers ends with no close, and its destructor
//                      ends the process.
//   race_the_stream    Each consumer is on a thread of its own and gets each item in order, with
//                      each form of the receive.  In half of the rounds some consumers close
//                      early.
//   race_the_close     Each consumer closes after some items, and the producer sends until it
//                      learns that no consumer is left.
//   run_a_wired_farm   Each worker receives each item and sends a result back through a wire of its
//                      own.  The bodies of the wires own the ends of the channel outside.
//
// The tests of the ring are in test_broadcast_ring.cpp.  test_channel_moved_from uses ends that
// a move or their close emptied.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
using Items = ::fixy::View<Item const>;
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The codes of an answer with no item.  No test pushes an item with such a number.
constexpr Item kEmpty = ~Item{0};
constexpr Item kEnded = ~Item{1};
constexpr Item kFull = ~Item{2};
constexpr Item kGone = ~Item{3};

[[nodiscard]] Item code_of(c::Received<Item> got) noexcept {
    return std::move(got).match([](Item item) noexcept { return item; }, [](c::RingEmpty) noexcept { return kEmpty; },
                                [](c::StreamEnded) noexcept { return kEnded; });
}
[[nodiscard]] Item code_of(c::Sent<c::ItemTaken> sent) noexcept {
    return std::move(sent).match([](c::ItemTaken) noexcept { return Item{1}; },
                                 [](c::LaneFull) noexcept { return kFull; },
                                 [](c::ConsumerGone) noexcept { return kGone; });
}
[[nodiscard]] Item code_of(c::Sent<std::size_t> sent) noexcept {
    return std::move(sent).match([](std::size_t count) noexcept { return Item{count}; },
                                 [](c::LaneFull) noexcept { return kFull; },
                                 [](c::ConsumerGone) noexcept { return kGone; });
}

void walk_the_channel() noexcept {
    using Shape = c::BroadcastOf<Item, c::LaneCells{4}, c::LaneCount{8}>;
    static_assert(Shape::consumer_count::check(0).is_none() && Shape::consumer_count::check(9).is_none());
    static_cast<void>(c::mint_broadcast<Shape>(
        eff::testing::test().alloc, Shape::consumer_count::constant<2>(),
        [](auto& channel, auto producer, auto consumers) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, consumers.size() == 2);
            auto slow = consumers.take_last().expect("the list holds two consumers");
            auto fast = consumers.take_last().expect("the list holds two consumers");
            CRUCIBLE_TEST_ASSERT(kTest, code_of(fast.try_receive()) == kEmpty);
            for (Item item = 0; item < 4; ++item)
                CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(item));
            for (Item item = 0; item < 4; ++item)
                CRUCIBLE_TEST_ASSERT(kTest, code_of(fast.try_receive()) == item);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(fast.try_receive()) == kEmpty && !producer.try_push(4));
            CRUCIBLE_TEST_ASSERT(kTest, code_of(slow.try_receive()) == 0 && producer.try_push(4));
            CRUCIBLE_TEST_ASSERT(kTest, !producer.try_push(5) && code_of(fast.try_receive()) == 4);
            // The slow consumer closes with four items that it did not receive.
            static_cast<void>(std::move(slow).close());
            CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(5) && !channel.has_each_side_ended());

            Item sum = 0;
            auto const add = [&sum](Items items) noexcept {
                for (Item const item : items)
                    sum += item;
            };
            CRUCIBLE_TEST_ASSERT(kTest, code_of(fast.try_receive_batch(add)) == 1 && sum == 5);
            static_cast<void>(std::move(producer).close());
            CRUCIBLE_TEST_ASSERT(kTest, code_of(fast.try_receive()) == kEnded);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(fast.try_receive_batch(add)) == kEnded && sum == 5);
            static_cast<void>(std::move(fast).close());
            CRUCIBLE_TEST_ASSERT(kTest, channel.has_each_side_ended());
            std::move(consumers).expect_empty("the list held two consumers");
        }));
}

void walk_the_sends() noexcept {
    using Shape = c::BroadcastOf<Item, c::LaneCells{4}, c::LaneCount{2}>;
    static_cast<void>(c::mint_broadcast<Shape>(
        eff::testing::test().alloc, Shape::consumer_count::constant<1>(),
        [](auto&, auto producer, auto consumers) noexcept {
            auto consumer = consumers.take_last().expect("the list holds one consumer");
            ::fixy::FixedArray<Item, 6> const items{0, 1, 2, 3, 4, 5};
            Items rest{items.view()};
            CRUCIBLE_TEST_ASSERT(kTest, code_of(producer.try_send_batch(rest)) == 4 && rest.size() == 2);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(producer.try_send_batch(rest)) == kFull && rest.size() == 2);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(producer.try_send(4)) == kFull);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive()) == 0 && code_of(consumer.try_receive()) == 1);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(producer.try_send(4)) == 1);
            static_cast<void>(std::move(consumer).close());
            // The ring takes the items that it has room for, and nobody receives them.
            CRUCIBLE_TEST_ASSERT(kTest, code_of(producer.try_send(5)) == 1);
            CRUCIBLE_TEST_ASSERT(kTest,
                                 code_of(producer.try_send(6)) == kGone && code_of(producer.try_send(6)) == kGone);
            CRUCIBLE_TEST_ASSERT(kTest, !producer.try_push(6) && code_of(producer.try_send_batch(rest)) == kGone);
            rest = rest.suffix_after(2);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(producer.try_send_batch(rest)) == 0);
            static_cast<void>(std::move(producer).close());
            std::move(consumers).expect_empty("the list held one consumer");
        }));
}

// The brand of each channel here is that of the one call site, so their ends have one type.
void mint_at_one_site() noexcept {
    using Shape = c::BroadcastOf<Item, c::LaneCells{2}, c::LaneCount{3}>;
    for (std::uint32_t round = 1; round <= 3; ++round) {
        Item const got = c::mint_broadcast<Shape>(
            eff::testing::test().alloc, Shape::consumer_count::check(round).expect("1 to 3"),
            [round](auto&, auto producer, auto consumers) noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, consumers.size() == round && producer.try_push(round));
                static_cast<void>(std::move(producer).close());
                Item sum = 0;
                for (Item left = round; left != 0; --left) {
                    auto consumer = consumers.take_last().expect("a round has a consumer for each turn");
                    sum += code_of(consumer.try_receive());
                    CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive()) == kEnded);
                    static_cast<void>(std::move(consumer).close());
                }
                std::move(consumers).expect_empty("each consumer took its turn");
                return sum;
            });
        CRUCIBLE_TEST_ASSERT(kTest, got == round * round);
    }
}

// A holder whose member returns early, so its end is lost and no rule sees it (the lost ends).
template <class End>
struct ForgetfulHolder final {
    End end;

    void finish(bool is_early) && noexcept {
        if (is_early) return;
        static_cast<void>(std::move(end).close());
    }
};

enum class LostEnd : std::uint8_t {
    producer,
    first_consumer,
    second_consumer,
};

template <LostEnd Lost>
void lose_an_end() noexcept {
    using Shape = c::BroadcastOf<Item, c::LaneCells{4}, c::LaneCount{2}>;
    auto body = [](auto&, auto producer, auto consumers) noexcept {
        ForgetfulHolder sender{std::move(producer)};
        ForgetfulHolder second{consumers.take_last().expect("the list holds two consumers")};
        ForgetfulHolder first{consumers.take_last().expect("the list holds two consumers")};
        std::move(sender).finish(Lost == LostEnd::producer);
        std::move(first).finish(Lost == LostEnd::first_consumer);
        std::move(second).finish(Lost == LostEnd::second_consumer);
        std::move(consumers).expect_empty("the list held two consumers");
    };
    static_cast<void>(c::mint_broadcast<Shape>(eff::testing::test().alloc, Shape::consumer_count::constant<2>(), body));
}

// The form of the receive of a race.
enum class Receive : std::uint8_t {
    single,
    batch,
    waiting,
};

constexpr std::size_t kMostConsumers = 15;
constexpr Item kRaceItems = 64;
using RaceShape = c::BroadcastOf<Item, c::LaneCells{8}, c::LaneCount{kMostConsumers}>;

// Receives until the stream ended or until count items came, and gives the count of the items.
template <Receive How, class Consumer, class Ctx>
[[nodiscard]] Item receive_up_to(Consumer& consumer, Ctx const& ctx, c::GroupEventCount& events, Item count) noexcept {
    Item next = 0;
    bool has_ended = false;
    auto const take = [&next](Item item) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, item == next);
        ++next;
    };
    auto const wait = [](c::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; };
    auto const end = [&has_ended](c::StreamEnded) noexcept { has_ended = true; };
    while (!has_ended && next < count) {
        if constexpr (How == Receive::single) {
            consumer.try_receive().match(take, wait, end);
        } else if constexpr (How == Receive::batch) {
            consumer
                .try_receive_batch([&take](Items items) noexcept {
                    for (Item const item : items)
                        take(item);
                })
                .match([](std::size_t /*count*/) noexcept {}, wait, end);
        } else {
            consumer.template receive_waiting<::slot_rig::ParkAtOnce>(ctx, events).match(take, end);
        }
    }
    return next;
}

// Gives each consumer to receive on a thread of its own, and the producer to send on this thread.
template <class ReceiveBody, class SendBody>
void run_race(WorkerCtx const& ctx, std::uint32_t consumer_count, ReceiveBody const& receive,
              SendBody const& send) noexcept {
    auto const count = RaceShape::consumer_count::check(consumer_count).expect("the race has 1 to 15 consumers");
    bool const has_joined = c::mint_broadcast<RaceShape>(
        eff::testing::test().alloc, count, [&](auto&, auto producer, auto consumers) noexcept {
            auto beside = [&send, own = std::move(producer)]() mutable noexcept {
                send(std::move(own));
                return true;
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(consumers),
                                                     receive, std::move(beside))
                .match([](bool is_joined) noexcept { return is_joined; },
                       [](auto /*refusal*/) noexcept -> bool { ::fixy::fatal("the door starts each consumer"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, has_joined);
}

template <Receive How>
void race_the_stream(std::uint32_t consumer_count, bool has_early_ends) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    c::GroupEventCount events{};
    auto const receive = [&events, has_early_ends](::fixy::thread::BesideIndex index, auto consumer,
                                                   auto const& own_ctx) noexcept {
        // The first consumer stays to the end.
        bool const is_early = has_early_ends && index.raw() % 2 == 1;
        Item const wanted = is_early ? Item{index.raw()} * 3 : kRaceItems + 1;
        Item const got = receive_up_to<How>(consumer, own_ctx, events, wanted);
        CRUCIBLE_TEST_ASSERT(kTest, is_early ? got >= wanted : got == kRaceItems);
        return std::move(consumer).close();
    };
    run_race(ctx, consumer_count, receive, [&ctx, &events](auto own) noexcept {
        for (Item item = 0; item < kRaceItems; ++item) {
            while (!own.try_push(item))
                CRUCIBLE_SPIN_PAUSE;
            if constexpr (How == Receive::waiting) events.notify_all(ctx);
        }
        static_cast<void>(std::move(own).close());
        if constexpr (How == Receive::waiting) events.notify_all(ctx);
    });
}

template <Receive How>
void race_the_close(std::uint32_t consumer_count) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    c::GroupEventCount events{};
    auto const receive = [&events](::fixy::thread::BesideIndex index, auto consumer, auto const& own_ctx) noexcept {
        Item const wanted = 5 + Item{index.raw()};
        CRUCIBLE_TEST_ASSERT(kTest, receive_up_to<How>(consumer, own_ctx, events, wanted) == wanted);
        return std::move(consumer).close();
    };
    run_race(ctx, consumer_count, receive, [&ctx, &events](auto own) noexcept {
        Item next = 0;
        Item code = 1;
        while (code != kGone) {
            code = code_of(own.try_send(next));
            if (code == 1) ++next;
            if (code == kFull) CRUCIBLE_SPIN_PAUSE;
            if constexpr (How == Receive::waiting) events.notify_all(ctx);
        }
        CRUCIBLE_TEST_ASSERT(kTest, code_of(own.try_send(next)) == kGone);
        static_cast<void>(std::move(own).close());
    });
}

struct FarmTag {};
constexpr Item kFarmItems = 100;

// The body of a worker: the square of each item goes into its wire.
template <class Consumer, class Out>
void send_squares(Consumer consumer, Out out) noexcept {
    for (bool has_ended = false; !has_ended;) {
        Item square = 0;
        consumer.try_receive().match([&square](Item item) noexcept { square = item * item; },
                                     [](c::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                                     [&has_ended](c::StreamEnded) noexcept { has_ended = true; });
        while (square != 0 && !out.try_push(square))
            CRUCIBLE_SPIN_PAUSE;
    }
    static_cast<void>(std::move(consumer).close());
    ::foundation::linear::drop(std::move(out));
}

// Sends each item, and also collects, so no worker waits for room for ever.
template <class Producer, class FirstIn, class SecondIn>
void send_and_collect(Producer producer, FirstIn first, SecondIn second) noexcept {
    Item sum = 0;
    Item results = 0;
    auto const add = [&sum, &results](::fixy::Option<Item> got) noexcept {
        for (Item const result : got) {
            sum += result;
            ++results;
        }
    };
    Item item = 1;
    while (results != 2 * kFarmItems) {
        if (item <= kFarmItems && producer.try_push(item)) ++item;
        add(first.try_pop());
        add(second.try_pop());
    }
    static_cast<void>(std::move(producer).close());
    ::foundation::linear::drop(std::move(first));
    ::foundation::linear::drop(std::move(second));
    // The squares of 1 to 100 have the sum 338350.
    CRUCIBLE_TEST_ASSERT(kTest, sum == 2 * 338350);
}
// Opens a wire for a worker, starts it, and gives the other end of the wire to go_on beside it.
template <class Consumer, class GoOn>
void run_wired_worker(WorkerCtx const& ctx, Consumer consumer, GoOn go_on) noexcept {
    auto root = perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::wire, FarmTag>>();
    using Wire = c::channel_t<Item, 4, decltype(root)>;
    Wire wire{};
    auto [push_token, pop_token] =
        perm::mint_permission_split<typename Wire::producer_tag, typename Wire::consumer_tag>(std::move(root));
    auto body = [&ctx, own = std::move(consumer), rest = std::move(go_on)](auto out, auto in) mutable noexcept {
        ::slot_rig::run_two_sides(
            ctx,
            [work = std::move(own), results = std::move(out)]() mutable noexcept {
                send_squares(std::move(work), std::move(results));
            },
            [last = std::move(rest), results = std::move(in)]() mutable noexcept {
                ::foundation::linear::call_once(std::move(last), std::move(results));
            });
    };
    c::with_ends(wire, std::move(push_token), std::move(pop_token), std::move(body));
}

void run_a_wired_farm() noexcept {
    using Shape = c::BroadcastOf<Item, c::LaneCells{8}, c::LaneCount{2}>;
    WorkerCtx const ctx{eff::testing::bg()};
    auto body = [&ctx](auto&, auto producer, auto consumers) noexcept {
        auto second = consumers.take_last().expect("the farm has two workers");
        auto first = consumers.take_last().expect("the farm has two workers");
        run_wired_worker(ctx, std::move(first),
                         [&ctx, to = std::move(producer), other = std::move(second)](auto one) mutable noexcept {
                             run_wired_worker(ctx, std::move(other),
                                              [all = std::move(to), in = std::move(one)](auto two) mutable noexcept {
                                                  send_and_collect(std::move(all), std::move(in), std::move(two));
                                              });
                         });
        std::move(consumers).expect_empty("the farm has two workers");
    };
    static_cast<void>(c::mint_broadcast<Shape>(eff::testing::test().alloc, Shape::consumer_count::constant<2>(), body));
}

}  // namespace

int main() {
    // The children start while the test has one thread.
    constexpr ::fixy::TextView kLostConsumer{"a consumer of a broadcast channel ended with no close"};
    ::fixy::check::expect_dies(kTest, lose_an_end<LostEnd::producer>,
                               ::fixy::TextView{"the producer of a broadcast channel ended with no close"});
    ::fixy::check::expect_dies(kTest, lose_an_end<LostEnd::first_consumer>, kLostConsumer);
    ::fixy::check::expect_dies(kTest, lose_an_end<LostEnd::second_consumer>, kLostConsumer);
    walk_the_channel();
    walk_the_sends();
    mint_at_one_site();
    ::fixy::check::pass(kTest, "  each consumer gets each item, and each side has one end\n");
    // Under ThreadSanitizer each atomic operation takes the lock of its word, so many consumers
    // that spin starve the producer.  Thus 15 consumers run only in the form that parks.
    for (std::uint32_t round = 0; round < 10; ++round) {
        bool const has_early_ends = round % 2 == 1;
        for (std::uint32_t consumers = 1; consumers <= 3; ++consumers) {
            race_the_stream<Receive::single>(consumers, has_early_ends);
            race_the_stream<Receive::batch>(consumers, has_early_ends);
            race_the_close<Receive::single>(consumers);
        }
        for (std::uint32_t const consumers : ::fixy::FixedArray<std::uint32_t, 4>{1, 2, 3, kMostConsumers}) {
            race_the_stream<Receive::waiting>(consumers, has_early_ends);
            race_the_close<Receive::waiting>(consumers);
        }
        run_a_wired_farm();
    }
    ::fixy::check::pass(kTest, "test_broadcast_channel: PASSED\n");
    return 0;
}
