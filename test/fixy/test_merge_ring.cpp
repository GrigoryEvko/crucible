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
//   - A batch push keeps the items that the lane did not take in the View of
//     the caller, so a push of that View again sends no item two times.
//   - A batch receive gives the items that a row of single pops gives from a
//     ring with the same pushes, in the same order.  A batch that fills its
//     run leaves the cursor on its lane.  A batch shares the quota of a visit
//     with the single pops, and it calls the callable of the room one time
//     for each lane whose tail it published.  A batch goes on past the copy of
//     the head of the consumer.
//   - A row of visits in place gives the items of a row of single pops, in the
//     same order.  A visit publishes the tail of its lane after its body
//     returned, and it then calls the callable of the room one time.
//   - A batch returns with each cell published, after a full run and after a
//     short run, so a producer that waits for room goes on while the consumer
//     waits for its answer.
//   - Producers on threads of their own, 1, 2, 4, 16 and 64 of them, push one
//     set of values in parts.  The consumer receives each value one time, the
//     values of each producer in the order of their pushes, and the same set
//     for each count of producers, with single pops and with batches.  Under
//     ThreadSanitizer, a missing order of a lane or of a claim is a race of
//     the cells or of the copies of a lane.  A producer whose lane is full
//     parks on the event count of its lane, and the consumer wakes it when it
//     publishes the tail of that lane (try_pop_freeing and
//     try_pop_batch_freeing).  The consumer parks on one event count when a walk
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
// part for each producer.  ThreadSanitizer finds a wrong order of a lane in each
// run, also with 2^15 values, and the other builds find one only by chance.  So
// a build with a sanitizer takes fewer values, which still go around each lane
// eight times.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
inline constexpr std::uint64_t kValues = std::uint64_t{1} << 17;
#else
inline constexpr std::uint64_t kValues = std::uint64_t{1} << 20;
#endif
inline constexpr std::size_t kMostProducers = 64;
using RaceRing = c::MergeRing<std::uint64_t, c::LaneCells{256}, c::LaneCount{kMostProducers}, TestOwner>;

using ProducerCount = ::fixy::thread::BesideCount<kMostProducers>;
using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

// A side of the race that finds its lane full or the ring empty spins for
// 2 microseconds, and then parks (fixy/concurrent/EventCount.h).
using c::operator""_us;
using WaitPolicy = c::SpinFor<2_us>;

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

// One batch of at most size items into a run of Count cells: the count of the
// items and the run.  build_fixed_array lends the cells as the ViewMut of a
// frame, and the batch takes the first size cells of it.
template <std::size_t Count, class Ring>
[[nodiscard]] auto pop_batch(Ring& ring, std::size_t size) noexcept {
    typename Ring::ConsumerProof const proof = TestOwner::consumer<Ring>();
    return ::fixy::build_fixed_array<std::uint64_t, Count>([&ring, &proof, size](auto run) noexcept -> std::size_t {
        return ring.try_pop_batch(proof, kNondet, ::fixy::take_prefix_up_to(std::move(run), size));
    });
}

// As pop_batch, and the batch calls freed with each lane whose tail it
// published.
template <std::size_t Count, class Ring, class Freed>
[[nodiscard]] auto pop_batch_freeing(Ring& ring, std::size_t size, Freed& freed) noexcept {
    typename Ring::ConsumerProof const proof = TestOwner::consumer<Ring>();
    return ::fixy::build_fixed_array<std::uint64_t, Count>(
        [&ring, &proof, size, &freed](auto run) noexcept -> std::size_t {
            return ring.try_pop_batch_freeing(proof, kNondet, ::fixy::take_prefix_up_to(std::move(run), size), freed);
        });
}

// True when a batch wrote the values of expected, in order, and no more.
template <std::size_t Count, std::size_t Expected>
[[nodiscard]] bool holds_in_order(std::size_t taken, ::fixy::FixedArray<std::uint64_t, Count> const& items,
                                  ::fixy::FixedArray<std::uint64_t, Expected> const& expected) noexcept {
    static_assert(Expected <= Count, "a batch writes at most the cells of its run");
    bool is_same = taken == Expected;
    std::size_t position = 0;
    for (std::uint64_t const value : expected.view()) {
        is_same = is_same && *items.get(position).expect("a position of the batch lies in its run") == value;
        ++position;
    }
    return is_same;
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
    ::fixy::View<std::uint64_t const> once = pushed.view();
    ::fixy::View<std::uint64_t const> again = pushed.view();
    CRUCIBLE_TEST_ASSERT(test, first.try_push_batch(once) == 3 && first.try_push_batch(again) == 3);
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

// A push of a batch into a lane with too little room pushes the first items
// and keeps the rest in the View of the caller.  A push of the same View
// again sends only the rest, so each item enters the lane one time and in
// order.  A batch of more items than the lane holds goes in over some pushes.
void a_batch_push_keeps_its_rest(TestRunnerCtx const& test) {
    TinyRing ring{};
    TinyRing::LaneLease lease = claim(ring);
    for (std::uint64_t value = 0; value < 5; ++value)
        CRUCIBLE_TEST_ASSERT(test, lease.try_push(value));
    ::fixy::FixedArray<std::uint64_t, 6> const batch{5, 6, 7, 8, 9, 10};
    ::fixy::View<std::uint64_t const> rest = batch.view();
    CRUCIBLE_TEST_ASSERT(test, lease.try_push_batch(rest) == 3 && rest.size() == 3);
    CRUCIBLE_TEST_ASSERT(test, *rest.get(0).expect("the rest holds three items") == 8);
    CRUCIBLE_TEST_ASSERT(test, lease.try_push_batch(rest) == 0 && rest.size() == 3);
    // The tail of a lane of eight cells moves at each second single pop, so
    // four pops free four cells for the producer.
    CRUCIBLE_TEST_ASSERT(test, TinyRing::tail_interval == 2);
    for (std::uint64_t value = 0; value < 4; ++value)
        CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == value);
    CRUCIBLE_TEST_ASSERT(test, lease.try_push_batch(rest) == 3 && rest.size() == 0);
    CRUCIBLE_TEST_ASSERT(test, lease.try_push_batch(rest) == 0);
    for (std::uint64_t value = 4; value < 11; ++value)
        CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == value);
    CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == kNoValue);

    ::fixy::FixedArray<std::uint64_t, 20> large{};
    for (::fixy::Index<20> const index : large.indices())
        large.set(index, 100 + index.raw());
    ::fixy::View<std::uint64_t const> left = large.view();
    std::uint64_t next = 100;
    bool is_in_order = true;
    while (left.size() != 0) {
        CRUCIBLE_TEST_ASSERT(test, lease.try_push_batch(left) != 0);
        for (std::size_t pop = 0; pop < 3; ++pop) {
            is_in_order = is_in_order && pop_value(ring) == next;
            ++next;
        }
    }
    for (std::uint64_t value = pop_value(ring); value != kNoValue; value = pop_value(ring)) {
        is_in_order = is_in_order && value == next;
        ++next;
    }
    CRUCIBLE_TEST_ASSERT(test, is_in_order && next == 120);
    std::move(lease).release();
    pass(test, "  a_batch_push_keeps_its_rest: PASSED\n");
}

// The ring of the comparison: three lanes, a quota of five items, and a
// deferred tail of 16 pops.
using CompareRing = c::MergeRing<std::uint64_t, c::LaneCells{64}, c::LaneCount{3}, TestOwner, c::LaneQuota{5}>;
inline constexpr std::size_t kCompareRounds = 300;
inline constexpr std::size_t kMostBatch = 13;

// The pushes of one round: lane k takes (round x 5 + k x 3) mod 9 items.  The
// value of an item names its lane, its round and its place in the round.
[[nodiscard]] bool push_round(CompareRing::LaneLease& lease, std::size_t round) noexcept {
    std::size_t const lane = lease.lane().raw();
    std::size_t const count = (round * 5 + lane * 3) % 9;
    bool is_pushed = true;
    for (std::size_t place = 0; place < count; ++place)
        is_pushed = is_pushed && lease.try_push(lane * 1000000 + round * 16 + place);
    return is_pushed;
}

// Two rings take the same pushes in each round.  The consumer of one takes a
// row of single pops.  The consumer of the other takes batches of 1 to 13
// items, after one single pop at the start of each third round, until a batch
// gives no item.  After each batch, the row takes as many items as the batch
// gave, and each item is the same.  A batch that empties a lane moves the
// cursor on at once, and the row moves it at its next pop.  So the two states
// differ after a batch that ended short, and no push comes then.  After a batch
// that filled its run, the two states are the same.  After the first such batch
// of a round, both rings take more items, so a later batch finds a lane with
// more items than the copy of its head shows.  A drain of both empty rings at
// the end of each round puts each cursor at lane 0, so each round starts from
// the same state.
void a_batch_is_a_prefix_of_a_row_of_pops(TestRunnerCtx const& test) {
    CompareRing rows{};
    CompareRing batches{};
    CompareRing::LaneLease row_first = claim(rows);
    CompareRing::LaneLease row_second = claim(rows);
    CompareRing::LaneLease row_third = claim(rows);
    CompareRing::LaneLease batch_first = claim(batches);
    CompareRing::LaneLease batch_second = claim(batches);
    CompareRing::LaneLease batch_third = claim(batches);
    CompareRing::ConsumerProof const proof = TestOwner::consumer<CompareRing>();
    bool is_same = true;
    std::uint64_t pushed = 0;
    std::uint64_t compared = 0;
    std::size_t size = 1;
    std::size_t second_pushes = 0;
    // Pushes the items of one round into both rings, and counts them.
    auto const push_both = [&](std::size_t round) noexcept {
        std::size_t const before = rows.size_approx(kNondet);
        bool const are_rows_pushed =
            push_round(row_first, round) && push_round(row_second, round) && push_round(row_third, round);
        bool const are_batches_pushed =
            push_round(batch_first, round) && push_round(batch_second, round) && push_round(batch_third, round);
        is_same = is_same && are_rows_pushed && are_batches_pushed;
        pushed += rows.size_approx(kNondet) - before;
    };
    drained_count = 0;
    for (std::size_t round = 0; round < kCompareRounds; ++round) {
        push_both(round);
        bool is_pushed_again = false;
        if (round % 3 == 0) {
            std::uint64_t const single = pop_value(batches);
            std::uint64_t const row_single = pop_value(rows);
            is_same = is_same && single == row_single;
            compared += single == kNoValue ? 0 : 1;
        }
        std::size_t taken = 1;
        while (taken != 0) {
            auto [count, items] = pop_batch<kMostBatch>(batches, size);
            taken = count;
            for (std::uint64_t const value :
                 items.view().window(0, count).expect("a batch fills a prefix of its run")) {
                std::uint64_t const row_value = pop_value(rows);
                is_same = is_same && row_value == value;
            }
            compared += count;
            if (count == size && !is_pushed_again) {
                // The items of another round, so each value stays unique.
                push_both(kCompareRounds + round);
                is_pushed_again = true;
                ++second_pushes;
            }
            size = 1 + (size * 7) % kMostBatch;
        }
        std::uint64_t const row_end = pop_value(rows);
        is_same = is_same && row_end == kNoValue;
        rows.drain(proof, AddDrained{});
        batches.drain(proof, AddDrained{});
    }
    CRUCIBLE_TEST_ASSERT(test, is_same);
    CRUCIBLE_TEST_ASSERT(test, compared == pushed && pushed > 1000);
    CRUCIBLE_TEST_ASSERT(test, second_pushes > kCompareRounds / 2);
    CRUCIBLE_TEST_ASSERT(test, drained_count == 0);
    std::move(row_first).release();
    std::move(row_second).release();
    std::move(row_third).release();
    std::move(batch_first).release();
    std::move(batch_second).release();
    std::move(batch_third).release();
    pass(test, "  a_batch_is_a_prefix_of_a_row_of_pops: PASSED for {} items\n", compared);
}

// Two rings take the same pushes in each round.  The consumer of one takes a row
// of single pops, and the consumer of the other takes visits in place until a
// visit gives no item, after one single pop at the start of each third round.
// Each visit gives the items that the row gives, in the same order.  A visit
// leaves its cursor and the count of its quota as the row does, so the two
// consumers keep one state with no drain between the rounds.
void a_row_of_visits_is_a_row_of_pops(TestRunnerCtx const& test) {
    CompareRing rows{};
    CompareRing visits{};
    CompareRing::LaneLease row_first = claim(rows);
    CompareRing::LaneLease row_second = claim(rows);
    CompareRing::LaneLease row_third = claim(rows);
    CompareRing::LaneLease visit_first = claim(visits);
    CompareRing::LaneLease visit_second = claim(visits);
    CompareRing::LaneLease visit_third = claim(visits);
    CompareRing::ConsumerProof const proof = TestOwner::consumer<CompareRing>();
    bool is_same = true;
    std::uint64_t compared = 0;
    for (std::size_t round = 0; round < kCompareRounds; ++round) {
        is_same = is_same && push_round(row_first, round) && push_round(row_second, round)
               && push_round(row_third, round) && push_round(visit_first, round) && push_round(visit_second, round)
               && push_round(visit_third, round);
        if (round % 3 == 0) {
            std::uint64_t const single = pop_value(visits);
            is_same = is_same && pop_value(rows) == single;
            compared += single == kNoValue ? 0 : 1;
        }
        std::size_t count = 1;
        while (count != 0) {
            // A visit takes at most the quota of five items of one lane.
            ::fixy::FixedList<std::uint64_t, CompareRing::quota> taken{};
            count = visits.try_visit(proof, kNondet, [&taken](::fixy::View<std::uint64_t const> items) noexcept {
                for (std::uint64_t const item : items)
                    static_cast<void>(taken.append(item).expect("a visit takes at most its quota"));
            });
            is_same = is_same && count == taken.size();
            for (std::uint64_t const item : taken) {
                std::uint64_t const row_value = pop_value(rows);
                is_same = is_same && row_value == item;
            }
            compared += count;
        }
        std::uint64_t const row_end = pop_value(rows);
        is_same = is_same && row_end == kNoValue;
    }
    CRUCIBLE_TEST_ASSERT(test, is_same && compared > 1000);
    std::move(row_first).release();
    std::move(row_second).release();
    std::move(row_third).release();
    std::move(visit_first).release();
    std::move(visit_second).release();
    std::move(visit_third).release();
    pass(test, "  a_row_of_visits_is_a_row_of_pops: PASSED for {} items\n", compared);
}

// A visit publishes the tail of its lane after its body returned, together with
// the deferred pops before it, and it calls the callable one time for that
// lane.  A visit of an empty ring calls no body and no callable.
void a_visit_calls_the_freed_lane_after_its_body(TestRunnerCtx const& test) {
    TinyRing ring{};
    TinyRing::LaneLease lease = claim(ring);
    std::size_t freed = 0;
    std::size_t freed_in_body = 0;
    std::size_t bodies = 0;
    auto const count_freed = [&freed](TinyRing::lane_index lane) noexcept {
        if (lane.raw() == 0) ++freed;
    };
    auto const body = [&freed, &freed_in_body, &bodies](::fixy::View<std::uint64_t const> /*items*/) noexcept {
        freed_in_body += freed;
        ++bodies;
    };
    TinyRing::ConsumerProof const proof = TestOwner::consumer<TinyRing>();
    for (std::uint64_t value = 0; value < 8; ++value)
        CRUCIBLE_TEST_ASSERT(test, lease.try_push(value));
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).value_or(kNoValue) == 0);
    CRUCIBLE_TEST_ASSERT(test, freed == 0 && !lease.try_push(8));
    // The eight cells bound a visit at two items.
    CRUCIBLE_TEST_ASSERT(test, ring.try_visit_freeing(proof, kNondet, body, count_freed) == 2);
    CRUCIBLE_TEST_ASSERT(test, freed == 1 && freed_in_body == 0 && bodies == 1);
    // The producer sees the cells of the single pop and of the visit.
    for (std::uint64_t value = 8; value < 11; ++value)
        CRUCIBLE_TEST_ASSERT(test, lease.try_push(value));
    CRUCIBLE_TEST_ASSERT(test, !lease.try_push(11));
    std::size_t taken = 0;
    while (std::size_t const count = ring.try_visit(proof, kNondet, [](::fixy::View<std::uint64_t const>) noexcept {}))
        taken += count;
    CRUCIBLE_TEST_ASSERT(test, taken == 8);
    CRUCIBLE_TEST_ASSERT(test, ring.try_visit_freeing(proof, kNondet, body, count_freed) == 0);
    CRUCIBLE_TEST_ASSERT(test, freed == 1 && bodies == 1);
    std::move(lease).release();
    pass(test, "  a_visit_calls_the_freed_lane_after_its_body: PASSED\n");
}

// A batch publishes the deferred pops of the single pop before it with its
// own, and it calls the callable one time for that lane.  A batch that fills
// its run leaves the cursor on its lane, so the single pop after it takes the
// next item of that lane and not the item of the second lane.  A batch of an
// empty ring publishes nothing and calls nothing.
void a_full_batch_keeps_the_cursor_on_its_lane(TestRunnerCtx const& test) {
    TinyRing ring{};
    TinyRing::LaneLease lease = claim(ring);
    TinyRing::LaneLease other = claim(ring);
    std::size_t freed = 0;
    auto const count_freed = [&freed](TinyRing::lane_index lane) noexcept {
        if (lane.raw() == 0) ++freed;
    };
    TinyRing::ConsumerProof const proof = TestOwner::consumer<TinyRing>();
    CRUCIBLE_TEST_ASSERT(test, lease.try_push(1) && lease.try_push(2) && lease.try_push(3));
    CRUCIBLE_TEST_ASSERT(test, ring.try_pop_freeing(proof, kNondet, count_freed).value_or(kNoValue) == 1);
    CRUCIBLE_TEST_ASSERT(test, freed == 0);
    {
        auto [taken, items] = pop_batch_freeing<8>(ring, 8, count_freed);
        CRUCIBLE_TEST_ASSERT(test, holds_in_order(taken, items, ::fixy::FixedArray<std::uint64_t, 2>{2, 3}));
    }
    CRUCIBLE_TEST_ASSERT(test, freed == 1);

    // The producer sees the whole room of the lane again.
    for (std::uint64_t value = 10; value < 18; ++value)
        CRUCIBLE_TEST_ASSERT(test, lease.try_push(value));
    CRUCIBLE_TEST_ASSERT(test, !lease.try_push(18));
    CRUCIBLE_TEST_ASSERT(test, other.try_push(100));
    {
        auto [taken, items] = pop_batch_freeing<8>(ring, 4, count_freed);
        CRUCIBLE_TEST_ASSERT(test, holds_in_order(taken, items, ::fixy::FixedArray<std::uint64_t, 4>{10, 11, 12, 13}));
    }
    CRUCIBLE_TEST_ASSERT(test, freed == 2);
    CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == 14);
    {
        auto [taken, items] = pop_batch_freeing<8>(ring, 8, count_freed);
        CRUCIBLE_TEST_ASSERT(test, holds_in_order(taken, items, ::fixy::FixedArray<std::uint64_t, 4>{15, 16, 17, 100}));
    }
    CRUCIBLE_TEST_ASSERT(test, freed == 3);
    {
        auto [taken, items] = pop_batch_freeing<8>(ring, 8, count_freed);
        CRUCIBLE_TEST_ASSERT(test, taken == 0);
    }
    CRUCIBLE_TEST_ASSERT(test, freed == 3);
    CRUCIBLE_TEST_ASSERT(test, ring.empty_approx(kNondet));
    std::move(lease).release();
    std::move(other).release();
    pass(test, "  a_full_batch_keeps_the_cursor_on_its_lane: PASSED\n");
}

// The quota of a visit counts the single pops and the items of a batch
// together, and each batch visits each lane at most one time.
void a_batch_shares_the_quota_with_single_pops(TestRunnerCtx const& test) {
    QuotaRing ring{};
    QuotaRing::LaneLease first = claim(ring);
    QuotaRing::LaneLease second = claim(ring);
    CRUCIBLE_TEST_ASSERT(test, first.try_push(1) && first.try_push(2) && first.try_push(3) && first.try_push(4));
    CRUCIBLE_TEST_ASSERT(test, second.try_push(10) && second.try_push(11) && second.try_push(12));
    CRUCIBLE_TEST_ASSERT(test, pop_value(ring) == 1);
    {
        auto [taken, items] = pop_batch<8>(ring, 8);
        CRUCIBLE_TEST_ASSERT(test, holds_in_order(taken, items, ::fixy::FixedArray<std::uint64_t, 3>{2, 10, 11}));
    }
    {
        auto [taken, items] = pop_batch<8>(ring, 8);
        CRUCIBLE_TEST_ASSERT(test, holds_in_order(taken, items, ::fixy::FixedArray<std::uint64_t, 3>{3, 4, 12}));
    }
    {
        auto [taken, items] = pop_batch<8>(ring, 8);
        CRUCIBLE_TEST_ASSERT(test, taken == 0);
    }
    std::move(first).release();
    std::move(second).release();
    pass(test, "  a_batch_shares_the_quota_with_single_pops: PASSED\n");
}

// A batch goes on past the copy of the head that the consumer holds.  The
// first batch leaves one item behind that copy, and the producer then pushes
// more items into the same lane.  The next batch takes them all before the item
// of the second lane, as a row of single pops does.
void a_batch_reads_past_its_copy_of_the_head(TestRunnerCtx const& test) {
    TinyRing ring{};
    TinyRing::LaneLease first = claim(ring);
    TinyRing::LaneLease second = claim(ring);
    CRUCIBLE_TEST_ASSERT(test, first.try_push(1) && first.try_push(2) && first.try_push(3));
    CRUCIBLE_TEST_ASSERT(test, second.try_push(100));
    {
        auto [taken, items] = pop_batch<8>(ring, 2);
        CRUCIBLE_TEST_ASSERT(test, holds_in_order(taken, items, ::fixy::FixedArray<std::uint64_t, 2>{1, 2}));
    }
    CRUCIBLE_TEST_ASSERT(test, first.try_push(4) && first.try_push(5) && first.try_push(6));
    {
        auto [taken, items] = pop_batch<8>(ring, 3);
        CRUCIBLE_TEST_ASSERT(test, holds_in_order(taken, items, ::fixy::FixedArray<std::uint64_t, 3>{3, 4, 5}));
    }
    CRUCIBLE_TEST_ASSERT(test, first.try_push(7));
    {
        auto [taken, items] = pop_batch<8>(ring, 8);
        CRUCIBLE_TEST_ASSERT(test, holds_in_order(taken, items, ::fixy::FixedArray<std::uint64_t, 3>{6, 7, 100}));
    }
    std::move(first).release();
    std::move(second).release();
    pass(test, "  a_batch_reads_past_its_copy_of_the_head: PASSED\n");
}

// The ring of the waits: a quota above the cells of a lane, so no quota ends a
// visit, and a full run leaves the cursor on its lane.
using RoomRing = c::MergeRing<std::uint64_t, c::LaneCells{16}, c::LaneCount{2}, TestOwner>;

// The words of a wait: the producer filled its lane, the consumer took its
// batch, and the producer answered.
struct RoomWords {
    ::fixy::Atomic<bool> is_lane_full{false};
    ::fixy::Atomic<bool> is_batch_taken{false};
    ::fixy::Atomic<bool> is_answered{false};
};

void wait_for(::fixy::Atomic<bool> const& word) noexcept {
    while (!word.load_acquire()) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The producer fills its lane, and its next batch of Freed items finds no room.
// The consumer takes one batch of at most Size items, and it then waits for an
// answer of the producer with no other receive.  The producer pushes its batch
// before it answers.  So the two go on only when the batch returned with each
// cell published.  The push comes after the acquire of the word of the
// consumer, so its first try sees the room, and a hidden cell fails the test in
// place of a wait with no end.  It gives true when the whole batch went in at
// that try and the consumer received each item in order.
template <std::size_t Size, std::size_t Freed>
[[nodiscard]] bool frees_the_waiting_producer() noexcept {
    constexpr std::size_t cells = RoomRing::lane_capacity;
    static_assert(Freed <= cells && Size <= 2 * cells);
    RoomRing ring{};
    RoomWords words{};
    auto const results =
        ::fixy::thread::run_joined_raw_probe(
            ::fixy::BgLoadCtx{eff::testing::bg()}, TestRunnerCtx{eff::testing::test()},
            "the ring and the words are the state of the wait", ::fixy::thread::ThreadOptions{},
            [&ring, &words]() noexcept {
                RoomRing::LaneLease lease = claim(ring);
                bool is_expected = true;
                for (std::uint64_t value = 0; value < cells; ++value)
                    is_expected = is_expected && lease.try_push(value);
                ::fixy::FixedArray<std::uint64_t, Freed> batch{};
                for (::fixy::Index<Freed> const index : batch.indices())
                    batch.set(index, cells + index.raw());
                ::fixy::View<std::uint64_t const> rest = batch.view();
                is_expected = is_expected && lease.try_push_batch(rest) == 0;
                words.is_lane_full.store_release(true);
                wait_for(words.is_batch_taken);
                is_expected = is_expected && lease.try_push_batch(rest) == Freed && rest.size() == 0;
                words.is_answered.store_release(true);
                std::move(lease).release();
                return is_expected;
            },
            [&ring, &words]() noexcept {
                wait_for(words.is_lane_full);
                auto [taken, items] = pop_batch<2 * cells>(ring, Size);
                words.is_batch_taken.store_release(true);
                wait_for(words.is_answered);
                std::uint64_t next = 0;
                bool is_expected = taken == Freed;
                for (std::uint64_t const value :
                     items.view().window(0, taken).expect("a batch fills a prefix of its run")) {
                    is_expected = is_expected && value == next;
                    ++next;
                }
                for (std::uint64_t value = pop_value(ring); value != kNoValue; value = pop_value(ring)) {
                    is_expected = is_expected && value == next;
                    ++next;
                }
                return is_expected;
            })
            .expect("the producer and the consumer start and join");
    return results.at(::fixy::index<0>()) && results.at(::fixy::index<1>()) && ring.empty_approx(kNondet)
        && ring.claimed_lanes_approx(kNondet) == 0;
}

// No batch returns with a cell that its producer cannot see (the room).  A run
// of 5 items ends full on its lane, and a run of 32 items ends short.
void a_batch_hides_no_cell_from_a_waiting_producer(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, (frees_the_waiting_producer<5, 5>()));
    CRUCIBLE_TEST_ASSERT(test, (frees_the_waiting_producer<32, RoomRing::lane_capacity>()));
    pass(test, "  a_batch_hides_no_cell_from_a_waiting_producer: PASSED\n");
}

// Runs producers on threads of their own and the consumer on the calling
// thread.  Producer k pushes the values from k x per to (k + 1) x per - 1 in
// order.  The consumer checks that the values of each producer grow, and
// marks each value in a bit set.  It gives true when it took each value one
// time.  The bit set takes 128 KiB of the frame, so each count of producers
// and each form keeps a frame of its own, and the caller holds one set at a
// time.  The consumer takes single pops or batches of at most kRaceBatch
// items.
enum class ReceiveForm : std::uint8_t {
    single,
    batch
};
inline constexpr std::size_t kRaceBatch = 64;

template <std::size_t Producers, ReceiveForm Form>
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
                   auto const take_value = [&is_whole, &next, &seen, &received](std::uint64_t value) noexcept {
                       auto const producer = ::fixy::Index<Producers>::check(value / per).expect("a value of a part");
                       is_whole = is_whole && value == producer.raw() * per + next.at(producer);
                       next.set(producer, next.at(producer) + 1);
                       auto const word = ::fixy::Index<kValues / 64>::check(value / 64).expect("a value of the set");
                       std::uint64_t const bit = std::uint64_t{1} << (value % 64);
                       is_whole = is_whole && (seen.at(word) & bit) == 0;
                       seen.set(word, seen.at(word) | bit);
                       ++received;
                   };
                   while (received < kValues) {
                       if constexpr (Form == ReceiveForm::single) {
                           ::fixy::Option<std::uint64_t> item = ::fixy::none;
                           c::wait_for<WaitPolicy>(bg, waits.items, [&ring, &proof, &item, &wake_lane]() noexcept {
                               item = ring.try_pop_freeing(proof, kNondet, wake_lane);
                               return item.is_some();
                           });
                           take_value(std::move(item).expect("the wait ends with an item"));
                       } else {
                           c::wait_for<WaitPolicy>(bg, waits.items, [&ring, &wake_lane, &take_value]() noexcept {
                               auto [count, cells] = pop_batch_freeing<kRaceBatch>(ring, kRaceBatch, wake_lane);
                               for (std::uint64_t const value :
                                    cells.view().window(0, count).expect("a batch fills a prefix of its run"))
                                   take_value(value);
                               return count != 0;
                           });
                       }
                   }
                   return is_whole && ring.try_pop(proof, kNondet).is_none();
               })
        .expect("the host starts the threads of the test");
}

void producers_keep_their_order_and_the_set(TestRunnerCtx const& test) {
    RaceRing ring{};
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<1, ReceiveForm::single>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<2, ReceiveForm::single>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<4, ReceiveForm::single>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<16, ReceiveForm::single>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<64, ReceiveForm::single>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<1, ReceiveForm::batch>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<2, ReceiveForm::batch>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<4, ReceiveForm::batch>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<16, ReceiveForm::batch>(ring)));
    CRUCIBLE_TEST_ASSERT(test, (producers_push_one_set<64, ReceiveForm::batch>(ring)));
    CRUCIBLE_TEST_ASSERT(test, ring.claimed_lanes_approx(kNondet) == 0);
    pass(test, "  producers_keep_their_order_and_the_set: PASSED for {} values with each form\n", kValues);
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
    a_batch_push_keeps_its_rest(test);
    a_batch_is_a_prefix_of_a_row_of_pops(test);
    a_row_of_visits_is_a_row_of_pops(test);
    a_visit_calls_the_freed_lane_after_its_body(test);
    a_full_batch_keeps_the_cursor_on_its_lane(test);
    a_batch_shares_the_quota_with_single_pops(test);
    a_batch_reads_past_its_copy_of_the_head(test);
    a_batch_hides_no_cell_from_a_waiting_producer(test);
    producers_keep_their_order_and_the_set(test);
    pass(test, "test_merge_ring: PASSED\n");
    return 0;
}
