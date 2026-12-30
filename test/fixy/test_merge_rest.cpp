// The rest of the consumer of a merge ring of one lane (the rest of fixy/concurrent/MergeRing.h
// and the rest of a stream of fixy/concurrent/SpscRing.h).
//
// One thread pushes and pops, and it asks the ring for the pauses of the next pop.  So each
// answer follows from the calls before it, and no clock decides.  A run is some pushes and then
// a pop of each item, so the consumer reads the head one time for each run.
//
//   start_after_some_runs     The first runs give no rest, and the next one does.
//   follow_the_last_run       The rest has one pause for each eight items of the last run.  A
//                             short run and a run past the bound give none, and both keep the
//                             count of the runs.
//   forget_after_a_wait       One empty answer keeps the count of the runs, and two in a row
//                             forget it.
//   burst_gives_no_rest       Bursts of fewer runs, each with a wait after it, never give a rest.
//   lanes_of_the_type,        A ring of one lane rests, and a ring of two lanes does not: with
//   lanes_of_the_constructor  the count of the lanes in the type and from the constructor.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeRing.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

// The owner of the rings of the test: it mints the proof of the one consumer.
struct RestOwner final {
    template <class Ring>
    [[nodiscard]] static typename Ring::ConsumerProof consumer() noexcept {
        return typename Ring::ConsumerProof{};
    }
};

// A lane of 64 cells: the bound of a run that gives a rest is 16 items.
template <c::LaneCount Lanes>
using Ring = c::MergeRing<std::uint64_t, c::LaneCells{64}, Lanes, RestOwner>;
using OneLane = Ring<c::LaneCount{1}>;

// The runs with items before the first rest.
constexpr std::uint32_t kRunsBefore = 16;

template <class Ring>
[[nodiscard]] std::uint32_t count_pauses(Ring& ring) noexcept {
    typename Ring::ConsumerProof const proof = RestOwner::consumer<Ring>();
    return ring.count_rest_pauses(proof).raw();
}

template <class Ring>
[[nodiscard]] bool finds_no_item(Ring& ring) noexcept {
    typename Ring::ConsumerProof const proof = RestOwner::consumer<Ring>();
    return ring.try_pop(proof, kNondet).is_none();
}

// One run of size items through the producer side of a lane.  Each pop gives the item of its
// push, and no pop but the first one of the run reads the head, so no other one would rest.
template <class Ring, class Producer>
void pass_a_run(Ring& ring, Producer& producer, std::uint64_t size) noexcept {
    typename Ring::ConsumerProof const proof = RestOwner::consumer<Ring>();
    for (std::uint64_t item = 1; item <= size; ++item)
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(item));
    for (std::uint64_t item = 1; item <= size; ++item) {
        CRUCIBLE_TEST_ASSERT(kTest, item == 1 || count_pauses(ring) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, ring.try_pop(proof, kNondet).value_or(0) == item);
    }
}

// The runs of one item that come before the first rest.  After them, each run of eight items or
// more can give a rest.
template <class Ring, class Producer>
void pass_the_first_runs(Ring& ring, Producer& producer) noexcept {
    for (std::uint32_t run = 0; run < kRunsBefore; ++run)
        pass_a_run(ring, producer, 1);
}

void start_after_some_runs() noexcept {
    OneLane ring{};
    OneLane::LaneLease lease = ring.claim_lane(kNondet).expect("the ring has a free lane");
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);
    for (std::uint32_t run = 1; run < kRunsBefore; ++run) {
        pass_a_run(ring, lease, 8);
        CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);
    }
    pass_a_run(ring, lease, 8);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 1);
    std::move(lease).release();
}

void follow_the_last_run() noexcept {
    OneLane ring{};
    OneLane::LaneLease lease = ring.claim_lane(kNondet).expect("the ring has a free lane");
    pass_the_first_runs(ring, lease);
    struct Case {
        std::uint64_t items = 0;
        std::uint32_t pauses = 0;
    };
    constexpr ::fixy::FixedArray<Case, 9> kCases{Case{1, 0},  Case{7, 0},  Case{8, 1},  Case{15, 1}, Case{16, 2},
                                                 Case{17, 0}, Case{64, 0}, Case{16, 2}, Case{1, 0}};
    for (Case const expected : kCases.view()) {
        pass_a_run(ring, lease, expected.items);
        CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == expected.pauses);
    }
    std::move(lease).release();
}

void forget_after_a_wait() noexcept {
    OneLane ring{};
    OneLane::LaneLease lease = ring.claim_lane(kNondet).expect("the ring has a free lane");
    pass_the_first_runs(ring, lease);
    pass_a_run(ring, lease, 16);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 2);

    // The pop after an empty answer reads the head at once, and one such answer is no wait.
    CRUCIBLE_TEST_ASSERT(kTest, finds_no_item(ring) && count_pauses(ring) == 0);
    pass_a_run(ring, lease, 16);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 2);

    CRUCIBLE_TEST_ASSERT(kTest, finds_no_item(ring) && finds_no_item(ring));
    pass_a_run(ring, lease, 16);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);
    std::move(lease).release();
}

void burst_gives_no_rest() noexcept {
    OneLane ring{};
    OneLane::LaneLease lease = ring.claim_lane(kNondet).expect("the ring has a free lane");
    for (std::uint32_t burst = 0; burst < 100; ++burst) {
        for (std::uint32_t run = 1; run < kRunsBefore; ++run) {
            pass_a_run(ring, lease, 16);
            CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);
        }
        CRUCIBLE_TEST_ASSERT(kTest, finds_no_item(ring) && finds_no_item(ring));
    }
    std::move(lease).release();
}

// The pauses after a run of 16 items through one lane, past the first runs.
template <class Ring, class Producer>
[[nodiscard]] std::uint32_t count_pauses_of_a_stream(Ring& ring, Producer& producer) noexcept {
    pass_the_first_runs(ring, producer);
    pass_a_run(ring, producer, 16);
    return count_pauses(ring);
}

template <c::LaneCount Lanes>
[[nodiscard]] std::uint32_t count_pauses_with_lanes_of_the_type() noexcept {
    Ring<Lanes> ring{};
    typename Ring<Lanes>::LaneLease lease = ring.claim_lane(kNondet).expect("the ring has a free lane");
    std::uint32_t const pauses = count_pauses_of_a_stream(ring, lease);
    std::move(lease).release();
    return pauses;
}

template <std::uint32_t Lanes>
[[nodiscard]] std::uint32_t count_pauses_with_lanes_of_the_constructor() noexcept {
    using Block = Ring<c::lanes_of_the_mint>;
    Block ring{eff::testing::test().alloc, c::MintedLaneCount::constant<Lanes>()};
    auto writer = ring.open_next_lane(RestOwner::consumer<Block>());
    return count_pauses_of_a_stream(ring, writer);
}

void lanes_of_the_type() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses_with_lanes_of_the_type<c::LaneCount{1}>() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses_with_lanes_of_the_type<c::LaneCount{2}>() == 0);
}

void lanes_of_the_constructor() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses_with_lanes_of_the_constructor<1>() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses_with_lanes_of_the_constructor<2>() == 0);
}

}  // namespace

int main() {
    start_after_some_runs();
    follow_the_last_run();
    forget_after_a_wait();
    burst_gives_no_rest();
    lanes_of_the_type();
    lanes_of_the_constructor();
    ::fixy::check::pass(kTest, "test_merge_rest: PASSED\n");
    return 0;
}
