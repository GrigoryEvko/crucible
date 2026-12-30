// The rest of the consumer of a merge ring of one lane (the rest of fixy/concurrent/MergeRing.h
// and the rest of a stream of fixy/concurrent/SpscRing.h).
//
// One thread pushes and pops, and it asks the ring for the pauses of the next pop.  So each
// answer follows from the calls before it, and no clock decides.  A run is some pushes and then
// a pop of each item, so the consumer reads the head one time for each run.
//
//   short_runs_give_no_rest   Runs of fewer than eight items never give a rest.
//   follow_the_last_run       The first run of eight items or more starts a stream, and it gives no
//                             rest.  In the stream, the rest has one pause for each eight items of
//                             the last run.  A short run and a run past the bound give none.
//   end_with_a_wait           An empty answer after a deferred pop keeps the stream, and one with no
//                             deferred pop ends it: the second one in a row, or the first one after
//                             a pop that published the tail.  The next long run then gives no rest.
//                             The pop after each empty answer reads the head at once.
//   rest_with_one_lane_alone  A lane block of one lane rests.  A block of two lanes and a ring
//                             with a fixed count of lanes do not.
//
// Each pop gives the item of its push, also in a stream, where a pop computes its position from
// the head (the cells of a stream).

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

// A lane of 64 cells: the bound of a run that gives a rest is 16 items, and each 16th pop
// publishes the tail.
template <c::LaneCount Lanes>
using Ring = c::MergeRing<std::uint64_t, c::LaneCells{64}, Lanes, RestOwner>;
using Block = Ring<c::lanes_of_the_mint>;
static_assert(Block::tail_interval == 16);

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

// One run of size items through the producer side of a lane.  No item comes two times in a test:
// the number of the run stands in its high part.  Each pop gives the item of its push, and no pop
// but the first one of the run reads the head, so no other one would rest.
template <class Ring, class Producer>
void pass_a_run(Ring& ring, Producer& producer, std::uint64_t size) noexcept {
    typename Ring::ConsumerProof const proof = RestOwner::consumer<Ring>();
    static constinit std::uint64_t run = 0;
    run += 1;
    std::uint64_t const first = run * 1000;
    for (std::uint64_t place = 0; place < size; ++place)
        CRUCIBLE_TEST_ASSERT(kTest, producer.try_push(first + place));
    for (std::uint64_t place = 0; place < size; ++place) {
        CRUCIBLE_TEST_ASSERT(kTest, place == 0 || count_pauses(ring) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, ring.try_pop(proof, kNondet).value_or(0) == first + place);
    }
}

void short_runs_give_no_rest() noexcept {
    Block ring{eff::testing::test().alloc, c::MintedLaneCount::constant<1>()};
    auto writer = ring.open_next_lane(RestOwner::consumer<Block>());
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);
    for (std::uint64_t round = 0; round < 40; ++round) {
        pass_a_run(ring, writer, round % 7 + 1);
        CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);
    }
}

void follow_the_last_run() noexcept {
    Block ring{eff::testing::test().alloc, c::MintedLaneCount::constant<1>()};
    auto writer = ring.open_next_lane(RestOwner::consumer<Block>());
    struct Case {
        std::uint64_t items = 0;
        std::uint32_t pauses = 0;
    };
    // The runs before the one of 64 items have 80 items, so each pop is published and each cell of
    // the lane is free.
    constexpr ::fixy::FixedArray<Case, 11> kCases{Case{8, 0},  Case{1, 0},  Case{7, 0}, Case{8, 1},
                                                  Case{15, 1}, Case{16, 2}, Case{8, 1}, Case{17, 0},
                                                  Case{64, 0}, Case{16, 2}, Case{1, 0}};
    for (Case const expected : kCases.view()) {
        pass_a_run(ring, writer, expected.items);
        CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == expected.pauses);
    }
}

void end_with_a_wait() noexcept {
    Block ring{eff::testing::test().alloc, c::MintedLaneCount::constant<1>()};
    auto writer = ring.open_next_lane(RestOwner::consumer<Block>());
    pass_a_run(ring, writer, 9);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);
    pass_a_run(ring, writer, 9);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 1);

    // Two of the 18 pops wait for their publish, so the consumer does not wait yet.
    CRUCIBLE_TEST_ASSERT(kTest, finds_no_item(ring) && count_pauses(ring) == 0);
    pass_a_run(ring, writer, 9);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 1);

    CRUCIBLE_TEST_ASSERT(kTest, finds_no_item(ring) && finds_no_item(ring));
    pass_a_run(ring, writer, 16);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);

    // The last pop of a run of 16 items publishes the tail, so one empty answer is enough.
    pass_a_run(ring, writer, 16);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 2 && finds_no_item(ring));
    pass_a_run(ring, writer, 16);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses(ring) == 0);
}

// The pauses after two runs of 16 items through one lane.
template <class Ring, class Producer>
[[nodiscard]] std::uint32_t count_pauses_of_a_stream(Ring& ring, Producer& producer) noexcept {
    pass_a_run(ring, producer, 16);
    pass_a_run(ring, producer, 16);
    return count_pauses(ring);
}

template <std::uint32_t Lanes>
[[nodiscard]] std::uint32_t count_pauses_of_a_block() noexcept {
    Block ring{eff::testing::test().alloc, c::MintedLaneCount::constant<Lanes>()};
    auto writer = ring.open_next_lane(RestOwner::consumer<Block>());
    return count_pauses_of_a_stream(ring, writer);
}

void rest_with_one_lane_alone() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses_of_a_block<1>() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses_of_a_block<2>() == 0);

    using Fixed = Ring<c::LaneCount{1}>;
    Fixed ring{};
    Fixed::LaneLease lease = ring.claim_lane(kNondet).expect("the ring has a free lane");
    CRUCIBLE_TEST_ASSERT(kTest, count_pauses_of_a_stream(ring, lease) == 0);
    std::move(lease).release();
}

}  // namespace

int main() {
    short_runs_give_no_rest();
    follow_the_last_run();
    end_with_a_wait();
    rest_with_one_lane_alone();
    ::fixy::check::pass(kTest, "test_merge_rest: PASSED\n");
    return 0;
}
