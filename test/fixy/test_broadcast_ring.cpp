// The broadcast ring of fixy/concurrent/BroadcastRing.h.
//
//   walk_the_room     A slow consumer stops the producer, also after the other one read each
//                     item.  Its end does not stop it, and with no consumer left a push says so,
//                     also to the next holder of the producer.
//   walk_the_stream   Batches that go in parts and wrap, a consumer that opens after some
//                     pushes, a consumer that goes to a next holder, and the end after the
//                     last item.
//   hand_the_stream_over
//                     A second producer opens on a running stream with no room.  It writes over
//                     no item that the consumer did not read, and it goes on at the next one.
//   refuse_an_open    An open past the last consumer, and an open of a producer after the end of
//                     the stream, end the process.
//   race_the_readers  One producer beside 1 to 15 consumers, each on a thread of its own.  Each
//                     consumer reads each item in order.  In half of the rounds one consumer
//                     ends early, and the others lose nothing.
//
// test_model_broadcast_ring searches each execution of small programs, with the wrong forms of
// the protocol.  test_channel_moved_from uses positions that a move or their end emptied.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/BroadcastRing.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The owner of the rings of the test: it makes the proof of a side for one call.
struct RingOwner final {
    template <class Proof>
    [[nodiscard]] static Proof prove() noexcept {
        return Proof{};
    }
};

template <std::size_t Cells>
using Ring = c::BroadcastRing<Item, Cells, RingOwner>;

// The two sides of a ring, each with its position.
template <class Of>
class Producer final {
    Of& ring_;
    typename Of::ProducerPosition own_;

public:
    explicit Producer(Of& ring) noexcept
        : ring_{ring}, own_{ring.open_producer(RingOwner::prove<typename Of::producer_proof>())} {}
    [[nodiscard]] bool try_push(Item item) noexcept {
        return ring_.try_push_proven(RingOwner::prove<typename Of::producer_proof>(), own_, item);
    }
    [[nodiscard]] std::size_t try_push_batch(::fixy::View<Item const> items) noexcept {
        return ring_.try_push_batch_proven(RingOwner::prove<typename Of::producer_proof>(), own_, items);
    }
    [[nodiscard]] bool has_no_consumer() const noexcept { return own_.has_no_consumer(); }
    void end() noexcept { ring_.end_producer_proven(RingOwner::prove<typename Of::producer_proof>(), std::move(own_)); }
};

// The codes of a visit with no item.  No visit reads so many items.
constexpr std::size_t kEmpty = ~std::size_t{0};
constexpr std::size_t kClosed = ~std::size_t{1};

template <class Of>
class Consumer final {
    Of& ring_;
    typename Of::ConsumerPosition own_;
    Item next_ = 0;
    bool is_in_order_ = true;

public:
    explicit Consumer(Of& ring) noexcept
        : ring_{ring}, own_{ring.open_next_consumer(RingOwner::prove<typename Of::consumer_proof>())} {}

    // The count of the items of one visit, or the code of the case.  Item k of each stream of
    // the test is k.
    [[nodiscard]] std::size_t visit() noexcept {
        auto const read = [&next = next_, &is_in_order = is_in_order_](::fixy::View<Item const> items) noexcept {
            for (Item const item : items) {
                is_in_order = is_in_order && item == next;
                ++next;
            }
        };
        return ring_.try_visit_proven(RingOwner::prove<typename Of::consumer_proof>(), own_, read)
            .match([](std::size_t count) noexcept { return count; }, [](c::RingEmpty) noexcept { return kEmpty; },
                   [](c::StreamEnded) noexcept { return kClosed; });
    }
    [[nodiscard]] bool has_read(Item count) const noexcept { return is_in_order_ && next_ == count; }
    void end() noexcept { ring_.end_consumer_proven(RingOwner::prove<typename Of::consumer_proof>(), std::move(own_)); }
};

[[nodiscard]] c::BroadcastConsumerCount count_of(std::uint32_t consumers) noexcept {
    return c::BroadcastConsumerCount::check(consumers).expect("a ring has at least one consumer");
}

void walk_the_room() noexcept {
    Ring<4> ring{eff::testing::test().alloc, count_of(3)};
    CRUCIBLE_TEST_ASSERT(kTest, ring.count_consumers() == 3);
    Consumer fast{ring};
    Consumer slow{ring};
    Consumer third{ring};
    Producer producer{ring};
    CRUCIBLE_TEST_ASSERT(kTest, fast.visit() == kEmpty);
    for (Item item = 0; item < 4; ++item)
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(item));
    CRUCIBLE_TEST_ASSERT(kTest, !producer.try_push(4) && !producer.has_no_consumer());
    CRUCIBLE_TEST_ASSERT(kTest, fast.visit() == 4 && third.visit() == 4 && fast.visit() == kEmpty);
    // Two consumers read each item, and the slow one still holds the producer back.
    CRUCIBLE_TEST_ASSERT(kTest, !producer.try_push(4) && !producer.try_push(4));
    CRUCIBLE_TEST_ASSERT(kTest, slow.visit() == 4 && slow.has_read(4));
    for (Item item = 4; item < 8; ++item)
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(item));
    CRUCIBLE_TEST_ASSERT(kTest, fast.visit() == 4 && third.visit() == 4 && !producer.try_push(8));
    // The slow consumer ends with four items that it did not read.
    slow.end();
    CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(8) && fast.visit() == 1);
    fast.end();
    // Nobody reads after the last end.  The ring still takes the items that it has room for,
    // and then each push says that no consumer is left.
    third.end();
    for (Item item = 9; item < 12; ++item)
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(item) && !producer.has_no_consumer());
    while (producer.try_push(12)) {}
    CRUCIBLE_TEST_ASSERT(kTest, producer.has_no_consumer() && !producer.try_push(12) && producer.has_no_consumer());
    // The next holder of the producer knows it before its first push.
    Producer next_holder{std::move(producer)};
    CRUCIBLE_TEST_ASSERT(kTest, next_holder.has_no_consumer() && !next_holder.try_push(12));
    next_holder.end();
}

void hand_the_stream_over() noexcept {
    Ring<2> ring{eff::testing::test().alloc, count_of(1)};
    Consumer consumer{ring};
    {
        Producer first{ring};
        CRUCIBLE_TEST_ASSERT(kTest, first.try_push(0) && first.try_push(1));
    }
    // The second producer goes on at the count of the first one.  The consumer read nothing, so
    // there is no room.
    Producer second{ring};
    CRUCIBLE_TEST_ASSERT(kTest, !second.try_push(2) && consumer.visit() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, second.try_push(2) && consumer.visit() == 1 && consumer.has_read(3));
    second.end();
    CRUCIBLE_TEST_ASSERT(kTest, consumer.visit() == kClosed);
    consumer.end();
}

void walk_the_stream() noexcept {
    Ring<8> ring{eff::testing::test().alloc, count_of(2)};
    Producer producer{ring};
    Consumer first{ring};
    ::fixy::FixedArray<Item, 20> items{};
    for (::fixy::Index<20> const index : items.indices())
        items.set(index, index.raw());
    ::fixy::View<Item const> rest{items.view()};
    CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest.prefix_up_to(0)) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest.prefix_up_to(5)) == 5);
    rest = rest.suffix_after(5);
    // The room of three items takes a part of the batch.
    CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest) == 3 && producer.try_push_batch(rest) == 0);
    rest = rest.suffix_after(3);

    // The second consumer opens after eight pushes, and it reads from the first item.
    Consumer second{ring};
    CRUCIBLE_TEST_ASSERT(kTest, first.visit() == 8 && second.visit() == 8);
    CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest.prefix_up_to(6)) == 6 && first.visit() == 6);
    rest = rest.suffix_after(6);
    // Six items lie before the end of the cells.  The next holder of the first position goes on
    // behind them.
    Consumer next_holder{std::move(first)};
    CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest) == 2 && second.visit() == 8);
    rest = rest.suffix_after(2);
    CRUCIBLE_TEST_ASSERT(kTest, producer.try_push_batch(rest) == 4);
    // The visit of items that wrap gives the ones up to the end of the cells.
    CRUCIBLE_TEST_ASSERT(kTest, next_holder.visit() == 2 && next_holder.visit() == 4);
    producer.end();
    CRUCIBLE_TEST_ASSERT(kTest, next_holder.visit() == kClosed && next_holder.visit() == kClosed);
    // The end of the stream comes after the last item.
    CRUCIBLE_TEST_ASSERT(kTest, second.visit() == 4 && second.visit() == kClosed);
    CRUCIBLE_TEST_ASSERT(kTest, next_holder.has_read(20) && second.has_read(20));
    next_holder.end();
    second.end();
}

void open_past_the_last_consumer() noexcept {
    Ring<4> ring{eff::testing::test().alloc, count_of(1)};
    Consumer first{ring};
    Consumer second{ring};
    static_cast<void>(first.visit() + second.visit());
}

void open_a_producer_after_the_end() noexcept {
    Ring<4> ring{eff::testing::test().alloc, count_of(1)};
    Producer producer{ring};
    producer.end();
    Producer late{ring};
    static_cast<void>(late.try_push(1));
}

constexpr Item kRaceItems = 600;
using RaceRing = Ring<16>;

// Starts a thread for each consumer that is left, and pushes the stream on the calling thread.
// The consumer with the number early ends after some items.
void race_the_readers(WorkerCtx const& ctx, RaceRing& ring, std::uint32_t left, std::uint32_t early) noexcept {
    if (left == 0) {
        Producer producer{ring};
        // With one consumer that ends early, nobody is left, and each later push finds no room.
        for (Item item = 0; item < kRaceItems && !producer.has_no_consumer();) {
            if (producer.try_push(item)) {
                ++item;
            } else {
                CRUCIBLE_SPIN_PAUSE;
            }
        }
        producer.end();
        return;
    }
    Item const last = left == early ? kRaceItems / 3 : kRaceItems;
    ::slot_rig::run_two_sides(
        ctx,
        [own = Consumer{ring}, last](auto const&) mutable noexcept {
            Item count = 0;
            bool has_ended = false;
            while (!has_ended && count < last) {
                std::size_t const got = own.visit();
                if (got == kEmpty) {
                    CRUCIBLE_SPIN_PAUSE;
                } else if (got == kClosed) {
                    has_ended = true;
                } else {
                    count += got;
                }
            }
            CRUCIBLE_TEST_ASSERT(kTest, own.has_read(count) && (last != kRaceItems || count == kRaceItems));
            own.end();
        },
        [&ctx, &ring, left, early]() noexcept { race_the_readers(ctx, ring, left - 1, early); });
}

void race_each_count() noexcept {
    struct Run {
        std::uint32_t consumers = 0;
        std::uint32_t rounds = 0;
    };
    WorkerCtx const ctx{eff::testing::bg()};
    for (Run const run : ::fixy::FixedArray<Run, 5>{Run{1, 20}, Run{2, 20}, Run{3, 20}, Run{7, 10}, Run{15, 4}}) {
        for (std::uint32_t round = 0; round < run.rounds; ++round) {
            RaceRing ring{eff::testing::test().alloc, count_of(run.consumers)};
            // An odd round has no early end.  The number of the consumer that ends early moves.
            race_the_readers(ctx, ring, run.consumers, round % 2 == 0 ? 1 + round / 2 % run.consumers : 0);
        }
    }
}

}  // namespace

int main() {
    // The children start while the test has one thread.
    ::fixy::check::expect_dies(kTest, open_past_the_last_consumer,
                               ::fixy::TextView{"each consumer of the broadcast ring is open"});
    ::fixy::check::expect_dies(kTest, open_a_producer_after_the_end,
                               ::fixy::TextView{"fatal invariant failed: !published.has_ended()"});
    walk_the_room();
    walk_the_stream();
    hand_the_stream_over();
    ::fixy::check::pass(kTest, "  a slow consumer stops the producer, and a consumer that ended does not\n");
    race_each_count();
    ::fixy::check::pass(kTest, "test_broadcast_ring: PASSED\n");
    return 0;
}
