// The packing of a memory plan beside its plain form, slot by slot.
//
// The packing gives each slot the lowest offset at which no slot before it in the
// order takes one of its bytes over its life.  The planner finds that offset with
// blocks of slots and with floors (src/PlanBlocks.h).  The plain form here walks all
// placed slots of the round, one after the other.  The two must give each slot of each
// set one offset, because the offset has one value.
//
// The shapes of the sets are the ones where the two parts work in different ways: one
// size or many sizes, and few slots or many that live together.  The counts stand
// around one block, two blocks and one round.
//
// Three changes of the blocks change no plan, so this test stays green for each:
//   - give_behind_ puts a slot at the border at the front of the next block, because the
//     slots stand in the same order there.
//   - give_before_ puts a slot at the border at the end of the block before, for the
//     same reason.
//   - pass_block_ reads the rows past the count of a block, because each one holds a slot
//     that is in another block of the round, or one of a round before, whose end is at
//     most a top.

#include "foundation/philox_stream.h"
#include "plan_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using crucible::MemoryPlan;
using crucible::OpIndex;
using crucible::SlotId;
using crucible::TensorSlot;
using ::foundation::effects::Alloc;

using Slots = ::fixy::HeapArray<TensorSlot>;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The slots of one round of the packing.
constexpr uint32_t kRoundSlots = uint32_t{1} << 14;

// How the slots of a set live.  Slot n is born at op n, but for the random shape.
enum class Lives : uint8_t {
    // Each slot lives until the next op.
    chain,
    // Two of three slots of the first half live until the mirrored op, as the results of
    // a forward pass live until the backward pass.
    mirrored,
    // A third of the slots of the first half live until the mirrored op, and each other
    // slot lives for at most six ops.
    model,
    // Births at random ops.  One of eight slots can live over the whole set.
    random,
};

enum class Sizes : uint8_t {
    one,
    many,
    // Twelve powers of two.
    powers,
};

struct Shape {
    Lives lives = Lives::chain;
    Sizes sizes = Sizes::one;
};

[[nodiscard]] uint64_t draw_bytes(::crucible::test::PhiloxStream& stream, Sizes sizes) noexcept {
    switch (sizes) {
        case Sizes::one:
            return 4096;
        case Sizes::powers:
            return uint64_t{256} << (stream.next_word() % 12);
        case Sizes::many:
        default:
            break;
    }
    const bool is_large = stream.next_word() % 4 == 0;
    return 1 + uint64_t{stream.next_word() % (is_large ? uint32_t{1} << 20 : uint32_t{1} << 14)};
}

[[nodiscard]] TensorSlot draw_slot(::crucible::test::PhiloxStream& stream, Shape shape, uint32_t id,
                                   uint32_t count) noexcept {
    uint32_t birth = id;
    uint32_t death = id + 1;
    const uint32_t mirrored = count - id;
    switch (shape.lives) {
        case Lives::mirrored:
            if (id < count / 2 && id % 3 != 0) death = mirrored;
            break;
        case Lives::model:
            death = id < count / 2 && stream.next_word() % 3 == 0 ? mirrored : id + stream.next_word() % 6;
            break;
        case Lives::random:
            birth = stream.next_word() % count;
            death = birth + stream.next_word() % (stream.next_word() % 8 == 0 ? count : 16);
            break;
        case Lives::chain:
        default:
            break;
    }
    TensorSlot slot{};
    slot.nbytes = draw_bytes(stream, shape.sizes);
    slot.birth_op = OpIndex{birth};
    slot.death_op = OpIndex{death};
    slot.slot_id = SlotId{id};
    return slot;
}

[[nodiscard]] Slots draw_slots(::crucible::test::PhiloxStream& stream, Shape shape, uint32_t count) noexcept {
    const auto draw_all = [&stream, shape, count](auto& lease) noexcept {
        for (uint32_t id = 0; id < count; ++id)
            lease.put(draw_slot(stream, shape, id, count));
    };
    return ::fixy::mint_heap_array_written<TensorSlot>(kAlloc, ::fixy::HeapCount<TensorSlot>::of_width(count),
                                                       draw_all);
}

// A slot with its bytes in the pool, in the order of the packing.
struct PackedSlot {
    uint64_t span = 0;
    uint64_t start = 0;
    uint32_t birth = 0;
    uint32_t death = 0;
    uint32_t id = 0;
    uint32_t pad = 0;
};

// The larger size first, then the longer life, then the earlier birth, then the lower id.
[[nodiscard]] constexpr bool is_packed_before(PackedSlot const& first, PackedSlot const& second) noexcept {
    if (first.span != second.span) return first.span > second.span;
    const uint32_t first_life = first.death - first.birth;
    const uint32_t second_life = second.death - second.birth;
    if (first_life != second_life) return first_life > second_life;
    if (first.birth != second.birth) return first.birth < second.birth;
    return first.id < second.id;
}

[[nodiscard]] constexpr uint64_t start_of(PackedSlot const& slot) noexcept { return slot.start; }

// The slots in the order of the packing, each with no start.
[[nodiscard]] ::fixy::HeapArray<PackedSlot> order_slots(::fixy::View<TensorSlot const> slots) noexcept {
    constexpr uint64_t kUnit = crucible::PoolAllocator::ALIGNMENT;
    auto ordered = ::fixy::mint_heap_array_with<PackedSlot>(
        kAlloc, ::fixy::HeapCount<PackedSlot>::expect_fits(slots.size(), "the sets of the test are small"),
        [slots](std::size_t position) noexcept -> PackedSlot {
            TensorSlot const& slot = *slots.get(position).expect("the array has the count of the slots");
            return PackedSlot{.span = (slot.nbytes + kUnit - 1) / kUnit * kUnit,
                              .start = 0,
                              .birth = slot.birth_op.raw(),
                              .death = slot.death_op.raw(),
                              .id = slot.slot_id.raw()};
        });
    auto room = ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<PackedSlot>::of(ordered), PackedSlot{});
    return ::fixy::with_mut(std::move(ordered), [&room](auto run) noexcept {
        room = ::fixy::with_mut(std::move(room), [&run](auto scratch) noexcept {
            CRUCIBLE_FATAL_INVARIANT(
                ::foundation::core::sort_stably(std::move(run), std::move(scratch), is_packed_before).is_ok());
        });
    });
}

[[nodiscard]] constexpr bool live_together(PackedSlot const& first, PackedSlot const& second) noexcept {
    return first.birth <= second.death && second.birth <= first.death;
}

// The plain form of the packing: one run of the placed slots of the round in the order of
// their starts, and a walk over all of them for each slot.  A slot starts at the highest
// end of the slots of the rounds before that live with it.  Gives the offset of each slot
// by its id.  Complexity: O(n^2).
[[nodiscard]] ::fixy::HeapArray<uint64_t> pack_plainly(::fixy::View<TensorSlot const> slots) {
    ::fixy::HeapArray<PackedSlot> ordered = order_slots(slots);
    auto offsets = ::fixy::mint_heap_array(
        kAlloc, ::fixy::HeapCount<uint64_t>::expect_fits(slots.size(), "a small set"), uint64_t{0});
    auto placed = ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<PackedSlot>::of_width(kRoundSlots), PackedSlot{});
    for (std::size_t position = 0; position < ordered.size(); ++position) {
        PackedSlot slot = *ordered.get(position).expect("the position is below the count");
        const std::size_t count = position % kRoundSlots;
        for (PackedSlot const& other : ordered.view().window(0, position - count).expect("the rounds before"))
            if (live_together(other, slot)) slot.start = ::fixy::max(slot.start, other.start + other.span);
        const ::fixy::View<PackedSlot const> earlier = placed.view().window(0, count).expect("a round fits the run");
        for (PackedSlot const& other : earlier) {
            if (!live_together(other, slot)) continue;
            if (other.start >= slot.start + slot.span) break;
            slot.start = ::fixy::max(slot.start, other.start + other.span);
        }
        const std::size_t place = ::fixy::find_lower_bound_by_key(earlier, start_of, slot.start + 1);
        placed = ::fixy::with_mut(std::move(placed), [place, count, slot](auto run) noexcept {
            ::fixy::copy_within(run, ::fixy::CopySource{::fixy::ElementCount{place}},
                                ::fixy::ElementCount{count - place},
                                ::fixy::CopyTarget{::fixy::ElementCount{place + 1}})
                .expect("a round fits the run");
            auto element = run.get_mut(place).expect("a round fits the run");
            *element = slot;
        });
        ordered.update(position, [&slot](PackedSlot& kept) noexcept { kept = slot; });
        offsets.update(slot.id, [&slot](uint64_t& offset) noexcept { offset = slot.start; });
    }
    return offsets;
}

// The end of the highest slot of the plan, in whole units of the pool.
[[nodiscard]] uint64_t highest_end_of(::fixy::View<TensorSlot const> slots) noexcept {
    constexpr uint64_t kUnit = crucible::PoolAllocator::ALIGNMENT;
    uint64_t highest = 0;
    for (TensorSlot const& slot : slots)
        highest = ::fixy::max(highest, slot.offset_bytes + (slot.nbytes + kUnit - 1) / kUnit * kUnit);
    return highest;
}

// Checks that the planner and the plain form give each slot of a set of the shape one
// offset, and that the pool ends with the highest slot.  The planner packs the set in one
// step and in a step for each slot, so each border between two slots, two rounds and two
// parts of the packing is once the end of a step (src/PlanPacking.h).
void expect_the_plain_plan(::crucible::test::PhiloxStream& stream, Shape shape, uint32_t count) {
    const Slots slots = draw_slots(stream, shape, count);
    const ::fixy::HeapArray<uint64_t> expected = pack_plainly(slots.view());
    constexpr ::fixy::FixedArray<crucible::PackingSteps, 2> kSteps{crucible::PackingSteps::whole,
                                                                   crucible::PackingSteps::one_slot};
    for (const crucible::PackingSteps steps : kSteps) {
        ::fixy::BumpArena<crucible::DagArena> arena =
            ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16});
        auto planned =
            crucible::test::plan_in_arena(kAlloc, arena, slots.view(), crucible::BackgroundThread::PlanTarget{}, steps);
        CRUCIBLE_TEST_ASSERT(kTest, planned.is_ok());
        const crucible::DagRef<MemoryPlan> plan = std::move(planned).expect("the test above found the plan");
        CRUCIBLE_TEST_ASSERT(kTest, plan->pool_bytes == highest_end_of(plan->slots.view()));
        for (auto [slot, offset] :
             plan->slots.view().walk().try_zip(expected.view().walk()).expect("one offset for each slot"))
            CRUCIBLE_TEST_ASSERT(kTest, slot->offset_bytes == *offset);
    }
}

constexpr ::fixy::FixedArray<Shape, 8> kShapes{
    Shape{.lives = Lives::chain, .sizes = Sizes::one},    Shape{.lives = Lives::chain, .sizes = Sizes::many},
    Shape{.lives = Lives::mirrored, .sizes = Sizes::one}, Shape{.lives = Lives::mirrored, .sizes = Sizes::many},
    Shape{.lives = Lives::random, .sizes = Sizes::one},   Shape{.lives = Lives::random, .sizes = Sizes::many},
    Shape{.lives = Lives::model, .sizes = Sizes::powers}, Shape{.lives = Lives::random, .sizes = Sizes::powers},
};

// Counts around one block and two blocks, and counts with some splits.
constexpr ::fixy::FixedArray<uint32_t, 12> kBlockCounts{1, 2, 63, 64, 65, 66, 127, 128, 129, 193, 500, 1500};

void test_shapes_around_a_block() {
    ::crucible::test::PhiloxStream stream{0x504C4231U};
    for (const Shape shape : kShapes) {
        for (const uint32_t count : kBlockCounts)
            expect_the_plain_plan(stream, shape, count);
    }
    ::fixy::check::pass(kTest, "  test_shapes_around_a_block: PASSED\n");
}

// Many random sets of some blocks, so the inserts meet each case of a full block.
void test_many_random_sets() {
    ::crucible::test::PhiloxStream stream{0x504C4232U};
    for (uint32_t round = 0; round < 60; ++round) {
        const Shape shape = kShapes.at(::fixy::Index<8>::check(round % 8).expect("a shape of the test"));
        expect_the_plain_plan(stream, shape, 1 + stream.next_word() % 700);
    }
    ::fixy::check::pass(kTest, "  test_many_random_sets: PASSED\n");
}

// Counts around one round.  A slot of the second round sees only the tops of the first,
// and the floors of the second round start at them.
void test_shapes_around_a_round() {
    ::crucible::test::PhiloxStream stream{0x504C4233U};
    expect_the_plain_plan(stream, Shape{.lives = Lives::chain, .sizes = Sizes::one}, kRoundSlots);
    expect_the_plain_plan(stream, Shape{.lives = Lives::random, .sizes = Sizes::many}, kRoundSlots + 1);
    expect_the_plain_plan(stream, Shape{.lives = Lives::model, .sizes = Sizes::powers}, kRoundSlots + 1000);
    expect_the_plain_plan(stream, Shape{.lives = Lives::mirrored, .sizes = Sizes::one}, kRoundSlots + 3000);
    ::fixy::check::pass(kTest, "  test_shapes_around_a_round: PASSED\n");
}

}  // namespace

int main() {
    test_shapes_around_a_block();
    test_many_random_sets();
    test_shapes_around_a_round();
    ::fixy::check::pass(kTest, "test_plan_blocks: all tests passed\n");
    return 0;
}
