// Tests of the pool form of fixy/concurrent/PermissionedChannel.h: producer
// shares and consumer shares over the MPMC ring of fixy/concurrent/MpmcRing.h.
//
// The walk on one thread opens two consumers and two producers of one
// channel, and reads the end of the stream: the last producer closes the
// channel, and each consumer reads StreamEnded after the last item.  The lease of
// the producer root drains the ring and opens the recombined access, which
// takes the consumer root out of its pool.  The pool counts the shares of its
// producers.  While a share is out, the root stays in, and while the root is out,
// the pool lends no share.  The run of many threads opens a
// producer handle and a consumer handle in the body of each thread.  Each item
// leaves one time, and each consumer reads StreamEnded only after each item left.
// A thread of the run waits on an event count that its peers notify, so a
// thread whose peer has no core parks and frees its core.  The tsan preset
// runs the same binary.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

// A thread of the run spins for 20 microseconds, and then parks on the event
// count that a peer notifies after its step.  The spin is longer than a step
// when each thread has a core, so the threads race with no park.  A thread
// whose peer has no core parks, and its core runs the peer.
using cc::operator""_us;
using WaitPolicy = cc::SpinFor<20_us>;

// The code of a receive: the item, which is not negative in each test, or one
// of these two codes.
constexpr std::int64_t kEmpty = -1;
constexpr std::int64_t kClosed = -2;

[[nodiscard]] std::int64_t code_of(cc::Received<std::uint32_t> received) noexcept {
    return std::move(received).match([](std::uint32_t item) noexcept { return std::int64_t{item}; },
                                     [](cc::RingEmpty) noexcept { return kEmpty; },
                                     [](cc::StreamEnded) noexcept { return kClosed; });
}

// Ends a producer handle, which is not linear in a pool, as the end of its
// scope does.
template <class Producer>
void end_producer(Producer /*ended*/) noexcept {}

// The value of a lend door.  No test takes a root out while it lends, so an
// empty lend ends the process.
template <class Value>
[[nodiscard]] Value expect_lent(::fixy::Option<Value> lent) noexcept {
    return std::move(lent).expect("the channel lends a share while no root is out");
}

// The same for a door whose body gives no value.
void expect_ran(::fixy::Option<::fixy::Unit> lent) noexcept {
    static_cast<void>(std::move(lent).expect("the channel lends a share while no root is out"));
}

// The user tag of each channel of the test.  Each test mints its own root, so
// each channel has a brand of its own.  The rule drop-door counts a line for
// each tag of a pool, so the test names one tag.
struct PoolTag {};

// Two consumers share the stream of two producers.  The end of the first
// producer leaves the channel open, and the end of the last closes it: each
// consumer then reads StreamEnded after the last item.  The walk holds at most two
// items in the ring of 8 cells, so each push finds room.
void walk_two_by_two() noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<std::uint32_t, 8, decltype(root)>;
    static_assert(Pool::channel_form == cc::ChannelForm::pool);
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    std::int64_t const steps = expect_lent(cc::with_consumer(channel, kNondet, [&channel](auto first) noexcept {
        return expect_lent(
            cc::with_consumer(channel, kNondet, [&channel, first = std::move(first)](auto second) mutable noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_receive(kNondet)) == kEmpty);
                expect_ran(cc::with_producer(channel, kNondet, [&channel](auto early) noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, early.try_push(1));
                    expect_ran(cc::with_producer(
                        channel, kNondet, [](auto late) noexcept { CRUCIBLE_TEST_ASSERT(kTest, late.try_push(2)); }));
                }));
                CRUCIBLE_TEST_ASSERT(kTest, channel.is_closed());
                CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_receive(kNondet)) == 1);
                CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_receive(kNondet)) == 2);
                CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_receive(kNondet)) == kClosed);
                CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_receive(kNondet)) == kClosed);
                expect_ran(cc::with_producer(channel, kNondet, [&first, &second](auto again) noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_receive(kNondet)) == kEmpty);
                    CRUCIBLE_TEST_ASSERT(kTest, again.try_push(3));
                    end_producer(std::move(again));
                    CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_receive(kNondet)) == 3);
                    CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_receive(kNondet)) == kClosed);
                }));
                return std::int64_t{1};
            }));
    }));
    CRUCIBLE_TEST_ASSERT(kTest, steps == 1);
}

// The items that the drop of the drain below ended.  The drop of a drain of a
// pool holds no state, so it counts into a cell of static storage.
Atomic<std::uint32_t> drained_items{0};

// The lease of the producer root opens the recombined access and the claim of
// a drain.  The access fills the ring, and the drain empties it.  The
// consumer pool lends again after each of them.
void walk_the_lease() noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<std::uint32_t, 8, decltype(root)>;
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    auto lease = channel.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out");
    lease.with_recombined_access([](auto& ring) noexcept {
        for (std::uint32_t item = 0; item < 3; ++item)
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_push(item));
    });
    CRUCIBLE_TEST_ASSERT(kTest, channel.size_approx(kNondet) == 3);
    {
        Pool::DrainClaim claim = lease.claim_drain();
        claim.drain([](std::uint32_t /*item*/) noexcept { static_cast<void>(drained_items.fetch_add_acq_rel(1)); });
    }
    CRUCIBLE_TEST_ASSERT(kTest, drained_items.load_acquire() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, channel.empty_approx(kNondet));
    std::move(lease).deposit();
    std::int64_t const code = expect_lent(cc::with_consumer(
        channel, kNondet, [](auto consumer) noexcept { return code_of(consumer.try_receive(kNondet)); }));
    CRUCIBLE_TEST_ASSERT(kTest, code == kEmpty);
}

// The pool counts the share of each live producer.  The producer root comes out only when no
// share is out, and while it is out, the pool lends no share.  After the deposit it lends again.
void count_the_shares() noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<std::uint32_t, 8, decltype(root)>;
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    CRUCIBLE_TEST_ASSERT(kTest, channel.outstanding_producers() == 0 && !channel.is_exclusive_active());
    expect_ran(cc::with_producer(channel, kNondet, [&channel](auto) noexcept {
        expect_ran(cc::with_producer(channel, kNondet, [&channel](auto) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, channel.outstanding_producers() == 2);
            channel.try_withdraw_producer_root(kNondet).expect_none("two producers hold a share");
        }));
        CRUCIBLE_TEST_ASSERT(kTest, channel.outstanding_producers() == 1);
    }));
    CRUCIBLE_TEST_ASSERT(kTest, channel.outstanding_producers() == 0);
    auto lease = channel.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out");
    CRUCIBLE_TEST_ASSERT(kTest, channel.is_exclusive_active());
    cc::with_producer(channel, kNondet, [](auto) noexcept {}).expect_none("the root of the producers is out");
    std::move(lease).deposit();
    CRUCIBLE_TEST_ASSERT(kTest, !channel.is_exclusive_active());
    expect_ran(cc::with_producer(channel, kNondet, [](auto) noexcept {}));
}

// close() of one of two producers gives its share back at once, and not at the end of its frame.
// The channel stays open for the other one, and the close of that one closes it.  A withdrawal and
// a deposit of the root open no producer, so the closed channel stays closed.
void close_each_producer() noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<std::uint32_t, 8, decltype(root)>;
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    auto const receive_code = [&channel]() noexcept {
        return expect_lent(cc::with_consumer(
            channel, kNondet, [](auto consumer) noexcept { return code_of(consumer.try_receive(kNondet)); }));
    };
    expect_ran(cc::with_producer(channel, kNondet, [&channel, &receive_code](auto first) noexcept {
        expect_ran(cc::with_producer(
            channel, kNondet, [&channel, &receive_code, first = std::move(first)](auto second) mutable noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, first.try_push(5));
                std::move(first).close();
                CRUCIBLE_TEST_ASSERT(kTest, channel.outstanding_producers() == 1 && !channel.is_closed());
                CRUCIBLE_TEST_ASSERT(kTest, receive_code() == 5 && receive_code() == kEmpty);
                std::move(second).close();
                CRUCIBLE_TEST_ASSERT(kTest, channel.outstanding_producers() == 0 && channel.is_closed());
                CRUCIBLE_TEST_ASSERT(kTest, receive_code() == kClosed);
                channel.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out").deposit();
                CRUCIBLE_TEST_ASSERT(kTest, channel.is_closed() && receive_code() == kClosed);
            }));
    }));
}

struct WireTag {};

// A lend door that lends no end calls no body, and it ends the body at end_unrun_body of
// foundation/Linear.h.  The body holds the producer of a wire, and the end of that producer closes
// the wire.  So the consumer of the wire sees the end after the refused lend.
void refuse_a_lend() noexcept {
    auto pool_root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<std::uint32_t, 8, decltype(pool_root)>;
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(pool_root));
    Pool pool{std::move(producer_root), std::move(consumer_root)};
    auto lease = pool.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out");
    auto wire_root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = cc::channel_t<std::uint32_t, 8, decltype(wire_root)>;
    auto [wire_producer, wire_consumer] =
        perm::mint_permission_split<Wire::producer_tag, Wire::consumer_tag>(std::move(wire_root));
    Wire wire{};
    bool const is_lent = cc::with_producer(wire, std::move(wire_producer), [&pool](auto producer) noexcept {
        return cc::with_producer(pool, kNondet,
                                 [held = std::move(producer)](auto) mutable noexcept { std::move(held).close(); })
            .is_some();
    });
    std::int64_t const code = cc::with_consumer(wire, std::move(wire_consumer), [](auto consumer) noexcept {
        std::int64_t const got = code_of(consumer.try_receive());
        ::foundation::linear::drop(std::move(consumer));
        return got;
    });
    std::move(lease).deposit();
    CRUCIBLE_TEST_ASSERT(kTest, !is_lent && code == kClosed);
}

// The shared state of one run of many threads.  The consumers count each item
// that they take, and each adds the key of its items and the squares of the
// keys at its end.  A lost item or an item taken two times moves the count or
// the sums.  A producer waits on room, which each receive notifies.  A
// consumer waits on opens, which each producer notifies after its open, and
// on items, which each push and the end of each producer notify.
struct Run {
    Atomic<std::uint32_t> taken{0};
    Atomic<std::uint64_t> key_sum{0};
    Atomic<std::uint64_t> square_sum{0};
    Atomic<bool> has_failed{false};
    cc::EventCount room{};
    cc::EventCount opens{};
    cc::EventCount items{};
};

constexpr std::uint32_t kPerProducer = 3000;

// Runs producers and consumers on one pool channel at the same time.  Each
// thread opens its handle in its own body.  Each consumer receives until
// Closed, and the end of the last producer closes the channel after its
// items, so the consumers take each item before they stop.  A producer pushes
// with push_waiting on room, and it notifies items after each push and after
// the end of its handle.  A consumer tries its receive in a wait on items
// until the receive gives an item or Closed, and it notifies room after each
// item.
void run_many_threads(std::uint32_t producers, std::uint32_t consumers) noexcept {
    CRUCIBLE_PRE(producers > 0 && consumers > 0 && producers + consumers <= 16);
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<std::uint32_t, 64, decltype(root)>;
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    Run run{};
    Atomic<std::uint32_t> opened{0};
    std::uint32_t const total = producers * kPerProducer;
    auto body = [&channel, &run, &opened, producers](::fixy::thread::BesideIndex index) noexcept {
        // The door gives the body no context, and a context names the thread
        // of its owner, so each thread makes its own.
        ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
        std::uint32_t const who = index.raw();
        if (who < producers) {
            expect_ran(cc::with_producer(channel, kNondet, [&ctx, &run, &opened, who](auto producer) noexcept {
                static_cast<void>(opened.fetch_add_acq_rel(1));
                run.opens.notify_all(ctx);
                for (std::uint32_t sequence = 0; sequence < kPerProducer; ++sequence) {
                    cc::push_waiting<WaitPolicy>(ctx, producer, run.room, who * kPerProducer + sequence);
                    run.items.notify_one(ctx);
                }
            }));
            // The end of the frame ended the share of the producer, and the end
            // of the last share closed the channel, so each consumer can read
            // the end.
            run.items.notify_all(ctx);
            return;
        }
        // A consumer waits until each producer opened its handle, so no
        // consumer reads the closed state of the fresh channel.
        cc::wait_for<WaitPolicy>(ctx, run.opens,
                                 [&opened, producers]() noexcept { return opened.load_acquire() >= producers; });
        expect_ran(cc::with_consumer(channel, kNondet, [&ctx, &run](auto consumer) noexcept {
            std::uint64_t key_sum = 0;
            std::uint64_t square_sum = 0;
            for (;;) {
                std::uint32_t item = 0;
                bool is_closed = false;
                cc::wait_for<WaitPolicy>(ctx, run.items, consumer, [&item, &is_closed](auto& handle) noexcept {
                    return handle.try_receive(kNondet).match(
                        [&item](std::uint32_t received) noexcept {
                            item = received;
                            return true;
                        },
                        [](cc::RingEmpty) noexcept { return false; },
                        [&is_closed](cc::StreamEnded) noexcept {
                            is_closed = true;
                            return true;
                        });
                });
                if (is_closed) break;
                run.room.notify_one(ctx);
                std::uint64_t const key = item;
                key_sum += key;
                square_sum += key * key;
                static_cast<void>(run.taken.fetch_add_acq_rel(1));
            }
            static_cast<void>(run.key_sum.fetch_add_acq_rel(key_sum));
            static_cast<void>(run.square_sum.fetch_add_acq_rel(square_sum));
        }));
    };
    using Count = ::fixy::thread::BesideCount<16>;
    ::fixy::thread::run_beside_each(::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                    Count::check(producers + consumers).expect("the count is at most 16"), body,
                                    []() noexcept {})
        .expect("the door starts the producers and the consumers");
    std::uint64_t key_sum = 0;
    std::uint64_t square_sum = 0;
    for (std::uint64_t key = 0; key < total; ++key) {
        key_sum += key;
        square_sum += key * key;
    }
    CRUCIBLE_TEST_ASSERT(kTest, run.taken.load_acquire() == total);
    CRUCIBLE_TEST_ASSERT(kTest, run.key_sum.load_acquire() == key_sum);
    CRUCIBLE_TEST_ASSERT(kTest, run.square_sum.load_acquire() == square_sum);
    CRUCIBLE_TEST_ASSERT(kTest, channel.is_closed() && channel.empty_approx(kNondet));
}

}  // namespace

int main() {
    walk_two_by_two();
    walk_the_lease();
    count_the_shares();
    close_each_producer();
    refuse_a_lend();
    run_many_threads(1, 1);
    run_many_threads(4, 4);
    run_many_threads(6, 2);
    run_many_threads(2, 6);
    ::fixy::check::pass(kTest, "test_pool_channel: OK\n");
    return 0;
}
