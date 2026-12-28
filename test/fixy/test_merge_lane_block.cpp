// The merge ring of fixy/concurrent/MergeRing.h with a lane block: the constructor takes the
// count of the lanes, and each open gives the next lane.
//
//   walk_the_doors          The drain gives the items lane by lane, a pop and a batch tell the
//                           index of each lane that they freed, and a batch walks the lanes
//                           from the cursor.
//   open_past_the_last_lane An open with no lane left ends the process, so no lane gets a
//                           second writer.
//
// test_merge_ring tests the walk of the ring, test_channel_moved_from pushes through a writer
// that a move or its end emptied, and test_merge_channel runs this form with threads.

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
struct BlockOwner final {
    template <class Ring>
    [[nodiscard]] static typename Ring::ConsumerProof consumer() noexcept {
        return typename Ring::ConsumerProof{};
    }
};

using Ring = c::MergeRing<std::uint64_t, c::LaneCells{8}, c::lanes_of_the_mint, BlockOwner>;

// The drop of a drain holds no state, so the items go into a variable of the namespace: two
// digits for each item, in their order.
std::uint64_t drained = 0;
struct KeepDigits final {
    void operator()(std::uint64_t item) const noexcept { drained = drained * 100 + item; }
};

void walk_the_doors() noexcept {
    Ring ring{eff::testing::test().alloc, c::MintedLaneCount::constant<3>()};
    Ring::ConsumerProof const proof = BlockOwner::consumer<Ring>();
    auto first = ring.open_next_lane(proof);
    auto second = ring.open_next_lane(proof);
    auto third = ring.open_next_lane(proof);
    CRUCIBLE_TEST_ASSERT(kTest, third.try_push(30) && first.try_push(10) && first.try_push(11));
    CRUCIBLE_TEST_ASSERT(kTest, ring.size_approx(kNondet) == 3 && !ring.empty_approx(kNondet));
    ring.drain(proof, KeepDigits{});
    CRUCIBLE_TEST_ASSERT(kTest, drained == 101130 && ring.empty_approx(kNondet));

    // The first lane is empty.  A lane of 8 cells publishes its tail at each second pop.
    for (std::uint64_t item = 0; item < 3; ++item)
        CRUCIBLE_TEST_ASSERT(kTest, second.try_push(20 + item) && third.try_push(30 + item));
    std::uint64_t freed_lanes = 0;
    auto freed = [&freed_lanes](c::MintedLane lane) noexcept { freed_lanes = freed_lanes * 10 + lane.raw(); };
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_pop_freeing(proof, kNondet, freed).value_or(0) == 20);
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_pop_freeing(proof, kNondet, freed).value_or(0) == 21);
    CRUCIBLE_TEST_ASSERT(kTest, freed_lanes == 1);
    auto [taken, items] =
        ::fixy::build_fixed_array<std::uint64_t, 16>([&ring, &proof, &freed](auto run) noexcept -> std::size_t {
            return ring.try_pop_batch_freeing(proof, kNondet, std::move(run), freed);
        });
    std::uint64_t batch = 0;
    for (std::uint64_t const item : items.view().prefix_up_to(taken))
        batch = batch * 100 + item;
    CRUCIBLE_TEST_ASSERT(kTest, batch == 22303132 && freed_lanes == 112);
}

void open_past_the_last_lane() noexcept {
    Ring ring{eff::testing::test().alloc, c::MintedLaneCount::constant<1>()};
    Ring::ConsumerProof const proof = BlockOwner::consumer<Ring>();
    auto first = ring.open_next_lane(proof);
    auto second = ring.open_next_lane(proof);
    static_cast<void>(first.try_push(1) && second.try_push(2));
}

}  // namespace

int main() {
    ::fixy::check::expect_dies(kTest, open_past_the_last_lane,
                               ::fixy::TextView{"each lane of the merge ring has its writer"});
    walk_the_doors();
    ::fixy::check::pass(kTest, "test_merge_lane_block: PASSED\n");
    return 0;
}
