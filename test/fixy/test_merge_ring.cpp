// The merge ring of fixy/concurrent/MergeRing.h.
//
//   - The rotation: the consumer takes at most the quota from the lane of its
//     cursor, then the next lane, and an empty walk gives no item.
//   - The bound: a claim past the count of the lanes gives no lease, a move
//     carries the lane, and a release gives the lane to the next claim.
//   - The reuse of a lane: the items that the last lease left come before the
//     items of the next lease of the lane.
//   - The room: a receive that publishes the tail of a lane calls its
//     callable with that lane, also when the publish ends the quota.
//   - The drain gives the items lane by lane, and leaves the cursor at lane 0.
//   - Producers on threads of their own, 1, 2, 4, 16 and 64 of them, push one
//     set of values in parts.  The consumer receives each value one time, the
//     values of each producer in the order of their pushes, and the same set
//     for each count of producers.  Under ThreadSanitizer, a missing order of a
//     lane or of a claim is a race of the cells or of the copies of a lane.
//     A producer whose lane is full parks on the event count of its lane, and
//     the consumer wakes it when it publishes the tail of that lane
//     (try_pop_freeing).  The consumer parks on one event count when a walk
//     finds no item, and each producer wakes it after each push.  So a thread
//     whose peer does not run sleeps in the kernel, and the count of the
//     instructions of the race does not grow with the load of the host.

#include <fixy/concurrent/MergeRing.h>

#include <fixy/concurrent/EventCount.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

// The owner of the rings of the test: it mints the proof of the one consumer.
struct TestOwner final {
    template <class Ring>
    [[nodiscard]] static typename Ring::ConsumerProof consumer() noexcept {
        return typename Ring::ConsumerProof{};
    }
};

using SmallRing = c::MergeRing<std::uint64_t, c::LaneCells{512}, c::LaneCount{2}, TestOwner>;
using TinyRing = c::MergeRing<std::uint64_t, c::LaneCells{8}, c::LaneCount{2}, TestOwner>;
using QuotaRing = c::MergeRing<std::uint64_t, c::LaneCells{8}, c::LaneCount{2}, TestOwner, c::LaneQuota{2}>;

// The values of the race: kValues values in all, split into equal parts, one
// part for each producer.
inline constexpr std::uint64_t kValues = std::uint64_t{1} << 20;
inline constexpr std::size_t kMostProducers = 64;
using RaceRing = c::MergeRing<std::uint64_t, c::LaneCells{256}, c::LaneCount{kMostProducers}, TestOwner>;

using ProducerCount = ::fixy::thread::BesideCount<kMostProducers>;
using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;

// A side of the race that finds its lane full or the ring empty spins for
// kWaitSpinNanos, and then parks (fixy/concurrent/EventCount.h).
inline constexpr std::uint32_t kWaitSpinNanos = 2000;
using WaitPolicy = c::SpinThenPark<kWaitSpinNanos>;

// The event counts of the race: the room of each lane, which its producer
// waits on and the consumer notifies after it publishes the tail of the lane,
// and the items, which the consumer waits on and each producer notifies after
// each push.
struct RaceWaits {
    c::EventCountRow<kMostProducers> room{};
    c::EventCount items{};
};

// The value of the next pop of the ring, or a value that no push gives.
inline constexpr std::uint64_t kNoValue = ~std::uint64_t{0};

template <class Ring>
[[nodiscard]] std::uint64_t pop_value(Ring& ring) noexcept {
    typename Ring::ConsumerProof const proof = TestOwner::consumer<Ring>();
    return ring.try_pop(proof, kNondet).value_or(kNoValue);
}

template <class Ring>
[[nodiscard]] typename Ring::LaneLease claim(Ring& ring) noexcept {
    return ring.claim_lane(kNondet).expect("the ring has a free lane");
}

void the_cursor_takes_a_quota_from_each_lane(TestRunnerCtx const& test) {
    SmallRing ring{};
    SmallRing::LaneLease first = claim(ring);
    SmallRing::LaneLease second = claim(ring);
    CRUCIBLE_TEST_ASSERT(test, first.lane().raw() == 0 && second.lane().raw() == 1);
    for (std::uint64_t value = 0; value < 300; ++value)
        CRUCIBLE_TEST_ASSERT(test, first.try_push(value));
    for (std::uint64_t value = 1000; value < 1010; ++value)
        CRUCIBLE_TEST_ASSERT(test, second.try_push(value));

    for (std::uint64_t value = 0; value < SmallRing::quota; ++value)
        CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == value);
    for (std::uint64_t value = 1000; value < 1010; ++value)
        CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == value);
    for (std::uint64_t value = SmallRing::quota; value < 300; ++value)
        CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == value);
    CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == kNoValue);
    CRUCIBLE_TEST_ASSERT(test, ring.empty_approx(kNondet));

    std::move(first).release();
    std::move(second).release();
    CRUCIBLE_TEST_ASSERT(test, ring.claimed_lanes_approx(kNondet) == 0);
    pass(test, "  the_cursor_takes_a_quota_from_each_lane: PASSED\n");
}

void a_claim_past_the_bound_gives_no_lease(TestRunnerCtx const& test) {
    TinyRing ring{};
    TinyRing::LaneLease first = claim(ring);
    TinyRing::LaneLease second = claim(ring);
    ::fixy::Option<TinyRing::LaneLease> const past = ring.claim_lane(kNondet);
    CRUCIBLE_TEST_ASSERT(test, past.is_none());
    CRUCIBLE_TEST_ASSERT(test, ring.claimed_lanes_approx(kNondet) == 2);

    std::move(first).release();
    TinyRing::LaneLease again = claim(ring);
    CRUCIBLE_TEST_ASSERT(test, again.lane().raw() == 0);

    // A move carries the lane, and the release of the lease that took it gives
    // the lane back.
    TinyRing::LaneLease moved = std::move(second);
    CRUCIBLE_TEST_ASSERT(test, moved.lane().raw() == 1);
    std::move(moved).release();
    CRUCIBLE_TEST_ASSERT(test, ring.claimed_lanes_approx(kNondet) == 1);
    std::move(again).release();
    CRUCIBLE_TEST_ASSERT(test, ring.claimed_lanes_approx(kNondet) == 0);
    pass(test, "  a_claim_past_the_bound_gives_no_lease: PASSED\n");
}

void a_reused_lane_keeps_the_items_of_the_last_lease(TestRunnerCtx const& test) {
    TinyRing ring{};
    TinyRing::LaneLease first = claim(ring);
    CRUCIBLE_TEST_ASSERT(test, first.try_push(1) && first.try_push(2) && first.try_push(3));
    std::move(first).release();

    TinyRing::LaneLease next = claim(ring);
    CRUCIBLE_TEST_ASSERT(test, next.lane().raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, next.try_push(4) && next.try_push(5));
    for (std::uint64_t value = 1; value <= 5; ++value)
        CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == value);
    CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == kNoValue);
    std::move(next).release();
    pass(test, "  a_reused_lane_keeps_the_items_of_the_last_lease: PASSED\n");
}

void a_published_tail_calls_the_freed_lane(TestRunnerCtx const& test) {
    TinyRing ring{};
    TinyRing::LaneLease lease = claim(ring);
    CRUCIBLE_TEST_ASSERT(test, TinyRing::tail_interval == 2);
    CRUCIBLE_TEST_ASSERT(test, lease.try_push(1) && lease.try_push(2) && lease.try_push(3));
    std::size_t freed = 0;
    auto const count_freed = [&freed](TinyRing::lane_index lane) noexcept {
        if (lane.raw() == 0) ++freed;
    };
    TinyRing::ConsumerProof const proof = TestOwner::consumer<TinyRing>();
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).value_or(kNoValue) == 1);
    CRUCIBLE_TEST_ASSERT(test, freed == 0);
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).value_or(kNoValue) == 2);
    CRUCIBLE_TEST_ASSERT(test, freed == 1);
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).value_or(kNoValue) == 3);
    CRUCIBLE_TEST_ASSERT(test, freed == 1);
    // The walk that finds no item leaves the lane, which publishes its tail.
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).is_none());
    CRUCIBLE_TEST_ASSERT(test, freed == 2);
    std::move(lease).release();
    pass(test, "  a_published_tail_calls_the_freed_lane: PASSED\n");
}

// The pop that publishes the tail is also the last pop of the quota, so the
// cursor leaves a lane with no deferred pop.  The receive still calls the
// callable for that publish.
void a_publish_at_the_end_of_a_quota_calls_the_freed_lane(TestRunnerCtx const& test) {
    QuotaRing ring{};
    QuotaRing::LaneLease lease = claim(ring);
    CRUCIBLE_TEST_ASSERT(test, QuotaRing::tail_interval == 2 && QuotaRing::quota == 2);
    CRUCIBLE_TEST_ASSERT(test, lease.try_push(1) && lease.try_push(2) && lease.try_push(3));
    std::size_t freed = 0;
    auto const count_freed = [&freed](QuotaRing::lane_index lane) noexcept {
        if (lane.raw() == 0) ++freed;
    };
    QuotaRing::ConsumerProof const proof = TestOwner::consumer<QuotaRing>();
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).value_or(kNoValue) == 1);
    CRUCIBLE_TEST_ASSERT(test, freed == 0);
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).value_or(kNoValue) == 2);
    CRUCIBLE_TEST_ASSERT(test, freed == 1);
    // The cursor walks the empty second lane, and comes back to the first.
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).value_or(kNoValue) == 3);
    CRUCIBLE_TEST_ASSERT(test, freed == 1);
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).is_none());
    CRUCIBLE_TEST_ASSERT(test, freed == 2);
    std::move(lease).release();
    pass(test, "  a_publish_at_the_end_of_a_quota_calls_the_freed_lane: PASSED\n");
}

// The drop of the drain: it adds each item to the sum of the test.  The drop
// of a drain holds no state, so the sum is a variable of the namespace.
std::uint64_t drained_sum = 0;
std::uint64_t drained_count = 0;

struct AddDrained final {
    void operator()(std::uint64_t item) const noexcept {
        drained_sum = drained_sum * 31 + item;
        ++drained_count;
    }
};

void a_drain_gives_the_lanes_in_order(TestRunnerCtx const& test) {
    SmallRing ring{};
    SmallRing::LaneLease first = claim(ring);
    SmallRing::LaneLease second = claim(ring);
    ::fixy::FixedArray<std::uint64_t, 3> const pushed{10, 11, 12};
    CRUCIBLE_TEST_ASSERT(test, first.try_push_batch(pushed.view()) == 3);
    CRUCIBLE_TEST_ASSERT(test, first.try_push_batch(pushed.view()) == 3);
    CRUCIBLE_TEST_ASSERT(test, second.try_push(20) && second.try_push(21));
    // A pop moves the cursor into the second lane, and the drain starts at the
    // first lane all the same.
    ::fixy::FixedArray<std::uint64_t, 7> const received{10, 11, 12, 10, 11, 12, 20};
    for (std::uint64_t const value : received.view())
        CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == value);
    CRUCIBLE_TEST_ASSERT(test, second.try_push(22));
    CRUCIBLE_TEST_ASSERT(test, first.try_push(13) && first.try_push(14));
    SmallRing::ConsumerProof const proof = TestOwner::consumer<SmallRing>();
    drained_sum = 0;
    drained_count = 0;
    ring.drain(proof, AddDrained{});
    CRUCIBLE_TEST_ASSERT(test, drained_count == 4);
    CRUCIBLE_TEST_ASSERT(test, drained_sum == ((13 * 31 + 14) * 31 + 21) * 31 + 22);
    CRUCIBLE_TEST_ASSERT(test, ring.empty_approx(kNondet) && ring.size_approx(kNondet) == 0);
    CRUCIBLE_TEST_ASSERT(test, first.try_push(15));
    CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == 15);
    std::move(first).release();
    std::move(second).release();
    pass(test, "  a_drain_gives_the_lanes_in_order: PASSED\n");
}

// Runs producers on threads of their own and the consumer on the calling
// thread.  Producer k pushes the values from k x per to (k + 1) x per - 1 in
// order.  The consumer checks that the values of each producer grow, and
// marks each value in a bit set.  It gives true when it took each value one
// time.  The bit set takes 128 KiB of the frame, so each count of producers
// keeps a frame of its own, and the caller does not hold five sets at once.
template <std::size_t Producers>
[[nodiscard, gnu::noinline]] bool producers_push_one_set(RaceRing& ring) noexcept {
    static_assert(kValues % Producers == 0);
    constexpr std::uint64_t per = kValues / Producers;
    RaceWaits waits{};
    return ::fixy::thread::run_beside_each(
               WorkerCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
               ProducerCount::check(Producers).expect("the count of producers is at most the bound"),
               [&ring, &waits](::fixy::thread::BesideIndex index) noexcept {
                   ::fixy::BgLoadCtx const bg{eff::testing::bg()};
                   RaceRing::LaneLease lease = ring.claim_lane(kNondet).expect("the ring has a lane for each producer");
                   c::EventCount& room = waits.room.at(lease.lane());
                   std::uint64_t const first = std::uint64_t{index.raw()} * per;
                   for (std::uint64_t value = first; value < first + per; ++value) {
                       c::wait_for<WaitPolicy>(bg, room, lease, [value](RaceRing::LaneLease& held) noexcept {
                           return held.try_push(value);
                       });
                       waits.items.notify_one(bg);
                   }
                   std::move(lease).release();
               },
               [&ring, &waits] noexcept {
                   ::fixy::BgLoadCtx const bg{eff::testing::bg()};
                   RaceRing::ConsumerProof const proof = TestOwner::consumer<RaceRing>();
                   ::fixy::FixedArray<std::uint64_t, kValues / 64> seen{};
                   ::fixy::FixedArray<std::uint64_t, Producers> next{};
                   bool is_whole = true;
                   std::uint64_t received = 0;
                   // Each publish of the tail of a lane wakes the producer of
                   // that lane.
                   auto const wake_lane = [&waits, &bg](RaceRing::lane_index lane) noexcept {
                       waits.room.at(lane).notify_one(bg);
                   };
                   while (received < kValues) {
                       ::fixy::Option<std::uint64_t> item = ::fixy::none;
                       c::wait_for<WaitPolicy>(bg, waits.items, [&ring, &proof, &item, &wake_lane]() noexcept {
                           item = ring.try_pop_freeing(proof, kNondet, wake_lane);
                           return item.is_some();
                       });
                       std::uint64_t const value = std::move(item).expect("the wait ends with an item");
                       auto const producer = ::fixy::Index<Producers>::check(value / per).expect("a value of a part");
                       is_whole = is_whole && value == producer.raw() * per + next.at(producer);
                       next.set(producer, next.at(producer) + 1);
                       auto const word = ::fixy::Index<kValues / 64>::check(value / 64).expect("a value of the set");
                       std::uint64_t const bit = std::uint64_t{1} << (value % 64);
                       is_whole = is_whole && (seen.at(word) & bit) == 0;
                       seen.set(word, seen.at(word) | bit);
                       ++received;
                   }
                   return is_whole && ring.try_pop(proof, kNondet).is_none();
               })
        .expect("the host starts the threads of the test");
}

void producers_keep_their_order_and_the_set(TestRunnerCtx const& test) {
    RaceRing ring{};
    CRUCIBLE_TEST_ASSERT(test, producers_push_one_set<1>(ring));
    CRUCIBLE_TEST_ASSERT(test, producers_push_one_set<2>(ring));
    CRUCIBLE_TEST_ASSERT(test, producers_push_one_set<4>(ring));
    CRUCIBLE_TEST_ASSERT(test, producers_push_one_set<16>(ring));
    CRUCIBLE_TEST_ASSERT(test, producers_push_one_set<64>(ring));
    CRUCIBLE_TEST_ASSERT(test, ring.claimed_lanes_approx(kNondet) == 0);
    pass(test, "  producers_keep_their_order_and_the_set: PASSED for {} values\n", kValues);
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    the_cursor_takes_a_quota_from_each_lane(test);
    a_claim_past_the_bound_gives_no_lease(test);
    a_reused_lane_keeps_the_items_of_the_last_lease(test);
    a_published_tail_calls_the_freed_lane(test);
    a_publish_at_the_end_of_a_quota_calls_the_freed_lane(test);
    a_drain_gives_the_lanes_in_order(test);
    producers_keep_their_order_and_the_set(test);
    pass(test, "test_merge_ring: PASSED\n");
    return 0;
}
