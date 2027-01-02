// The layouts of a round of the packing (src/PlanCells.h), with the count of the sweeps of its
// searches, and the plans beside the plain form (test/plain_plan.h).
//
// A search in cells takes turns between its runs, and each turn is a sweep.  Slots that stand on each
// other in the shape of a staircase, each one in another cell, make a turn for each slot below.  So
// the count of the sweeps grows with the square of the slots.  The packing bounds it:
//   - A round whose slots meet a large part of it begins with one list, and makes no sweep in cells
//   - A slot whose search took many turns goes into the list, so stairs make few sweeps
//   - A round in cells that made far more sweeps than one list costs goes on with one list
//   - Slots of a trace stay in cells, and make some sweeps for each slot
// A plan with few slots takes no round (src/PlanFewSlots.h).  The list alone stands beside a plain walk,
// with sizes in any order.
//
// The counts are the same on each host, so the bounds need no clock.

#include "../src/PlanFewSlots.h"
#include "../src/PlanPacking.h"
#include "foundation/philox_stream.h"
#include "plain_plan.h"
#include "test_part.h"

#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using crucible::OpIndex;
using crucible::PackingPace;
using crucible::PackingSteps;
using crucible::RegionPacker;
using crucible::SlotId;
using crucible::SlotPacking;
using crucible::TensorSlot;
using crucible::plan_blocks::BlockHead;
using crucible::plan_blocks::BlockPiece;
using crucible::plan_blocks::BlockPoint;
using crucible::plan_blocks::count_most_blocks;
using crucible::plan_blocks::count_pieces;
using crucible::plan_blocks::kBlockPacks;
using crucible::plan_blocks::kBlockRows;
using crucible::plan_blocks::kPieceBlocks;
using crucible::plan_blocks::PlacedBlocks;
using crucible::plan_cells::PlanShape;
using crucible::plan_cells::RoundRows;
using crucible::plan_few::kFewSlots;
using crucible::plan_lives::life_of;
using crucible::plan_lives::OpLife;
using crucible::plan_lives::units_of;
using crucible::plan_rows::PlacedSlot;
using ::crucible::test::PhiloxStream;

using Slots = ::fixy::HeapArray<TensorSlot>;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;
constexpr ::fixy::Fmt<> kMemory{"the heap gives the memory of each layout"};

struct Life {
    uint32_t birth = 0;
    uint32_t death = 0;
};

// One set of slots: the share of the slots in the special shape, in percent, and the rest with lives of
// at most `longest` ops over the plan.
enum class Special : uint8_t {
    // Two of three slots stand on stairs of 128 ops, and the third one lives over all stairs.
    staircase,
    // The same, but the third one is born on its own stair.
    long_from_its_stair,
    // Each slot lives from the first ops to the last ones.
    whole,
    // Each slot has one birth and a life of 100 ops.
    one_place,
};

struct Shape {
    uint32_t slots = 0;
    uint32_t ops = 0;
    Special special = Special::staircase;
    uint32_t percent = 0;
    uint32_t longest = 0;
    uint32_t stairs = 18;
    // True when each special slot is larger than each other one, so the special slots come first.
    bool is_special_large = true;
};

[[nodiscard]] Life clamp_life(uint32_t birth, uint32_t length, uint32_t ops) noexcept {
    const uint32_t first = ::fixy::min(birth, ops - 1);
    return Life{.birth = first, .death = ::fixy::min(first + length, ops - 1)};
}

[[nodiscard]] Life draw_life(PhiloxStream& stream, Shape const& shape, uint32_t id) noexcept {
    if (id % 100 >= shape.percent)
        return clamp_life(stream.next_word() % shape.ops, stream.next_word() % (shape.longest + 1), shape.ops);
    switch (shape.special) {
        case Special::staircase:
            if (id % 3 == 2) return clamp_life(stream.next_word() % 128, 1900 + stream.next_word() % 140, shape.ops);
            return clamp_life((shape.stairs - 1 - id % shape.stairs) * 128 + stream.next_word() % 4,
                              120 + stream.next_word() % 8, shape.ops);
        case Special::long_from_its_stair:
            return clamp_life((shape.stairs - 1 - id % shape.stairs) * 128 + stream.next_word() % 4,
                              id % 3 == 2 ? 1900 : 120, shape.ops);
        case Special::whole:
            return Life{.birth = stream.next_word() % 64, .death = shape.ops - 1 - stream.next_word() % 64};
        case Special::one_place:
        default:
            return clamp_life(shape.ops / 2, 100, shape.ops);
    }
}

// The special slots get smaller from one to the next, so the order of the packing is the order of their
// ids.  The other slots have sizes among them.
[[nodiscard]] Slots draw_slots(PhiloxStream& stream, Shape const& shape) noexcept {
    return ::fixy::mint_heap_array_written<TensorSlot>(
        kAlloc, ::fixy::HeapCount<TensorSlot>::of_width(shape.slots), [&stream, &shape](auto& lease) noexcept {
            for (uint32_t id = 0; id < shape.slots; ++id) {
                const Life life = draw_life(stream, shape, id);
                const bool is_large = shape.is_special_large && id % 100 < shape.percent;
                const uint32_t units = is_large ? 2 * shape.slots - id : 1 + stream.next_word() % shape.slots;
                TensorSlot slot{};
                slot.nbytes = uint64_t{units} * 256;
                slot.birth_op = OpIndex{life.birth};
                slot.death_op = OpIndex{life.death};
                slot.slot_id = SlotId{id};
                lease.put(slot);
            }
        });
}

// What a packing did: the sweeps in the cells of all rounds, and the layouts of its rounds.
struct Work {
    uint64_t sweeps = 0;
    bool had_cells = false;
    bool had_one_list = false;
};

// Packs a copy of the slots in steps of one slot, and reads the counts after each step.
[[nodiscard]] Work pack(::fixy::View<TensorSlot const> slots) noexcept {
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16});
    return ::foundation::core::with_arena_frame(arena, [slots](auto& frame) noexcept {
        auto copy = frame.template build_array<TensorSlot>(
            kAlloc, ::fixy::ElementCount{slots.size()}, [slots](::fixy::RunStart at) noexcept {
                return *slots.get(at.value().raw()).expect("a position is below the count of the slots");
            });
        auto run = copy.weaken();
        const ::fixy::View<TensorSlot> held = run.view();
        return RegionPacker::begin_slots(kAlloc, held)
            .match(
                [held](SlotPacking packing) noexcept {
                    Work work{};
                    uint64_t sweeps_before = 0;
                    while (packing.advance(kAlloc, held, PackingPace{PackingSteps::one_slot}).is_none()) {
                        crucible::plan_cells::RoundCounts const& counts = packing.round_counts();
                        // A round that begins sets its count back to zero.
                        work.sweeps += counts.sweeps - (counts.sweeps < sweeps_before ? 0 : sweeps_before);
                        sweeps_before = counts.sweeps;
                        work.had_one_list |= counts.is_one_list;
                        work.had_cells |= counts.slots != 0 && !counts.is_one_list;
                    }
                    return work;
                },
                [](SlotPacking::End /*end*/) noexcept { return Work{}; });
    });
}

[[nodiscard]] Work pack_beside_the_plain_plan(PhiloxStream& stream, Shape const& shape, ::fixy::TextView name) {
    const Slots slots = draw_slots(stream, shape);
    crucible::test::expect_the_plain_plan(kTest, kAlloc, slots.view());
    const Work work = pack(slots.view());
    ::fixy::report(::fixy::Sink::Out, "  {}: {} slots, {} sweeps in cells\n", name, shape.slots, work.sweeps);
    return work;
}

// A slot of a round in cells has few sweeps in the mean, also when the round ends with one list: the
// bound of RoundCounts::has_many_sweeps, and the sweeps of one search more.
[[nodiscard]] constexpr uint64_t bound_sweeps(uint64_t slots) noexcept { return slots * (49 + slots / 128); }

// Draws internal slots with few sizes, zero among them, and an external slot before some of them.
[[nodiscard]] Slots draw_few_slots(PhiloxStream& stream, uint32_t internal, uint32_t external) noexcept {
    constexpr uint32_t kOps = 30;
    return ::fixy::mint_heap_array_written<TensorSlot>(
        kAlloc, ::fixy::HeapCount<TensorSlot>::of_width(internal + external),
        [&stream, internal, external](auto& lease) noexcept {
            for (uint32_t id = 0; id < internal + external; ++id) {
                const Life life = clamp_life(stream.next_word() % kOps, stream.next_word() % kOps, kOps);
                TensorSlot slot{};
                slot.nbytes = uint64_t{stream.next_word() % 9} * 100;
                slot.birth_op = OpIndex{life.birth};
                slot.death_op = OpIndex{life.death};
                slot.slot_id = SlotId{id};
                slot.is_external = id % 2 == 0 && id / 2 < external;
                lease.put(slot);
            }
        });
}

// True when the packing of a copy of the slots ends with its begin, so it made no table.
[[nodiscard]] bool ends_at_once(::fixy::View<TensorSlot const> slots) noexcept {
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16});
    return ::foundation::core::with_arena_frame(arena, [slots](auto& frame) noexcept {
        auto copy = frame.template build_array<TensorSlot>(
            kAlloc, ::fixy::ElementCount{slots.size()}, [slots](::fixy::RunStart at) noexcept {
                return *slots.get(at.value().raw()).expect("a position is below the count of the slots");
            });
        auto run = copy.weaken();
        return RegionPacker::begin_slots(kAlloc, run.view())
            .match([](SlotPacking /*packing*/) noexcept { return false; },
                   [](SlotPacking::End /*end*/) noexcept { return true; });
    });
}

// The packing walks the placed slots up to kFewSlots internal ones, and takes the tables above that
// count.  An external slot does not count.  Each count around the border gets the plain plan.
void test_few_slots_take_no_table() {
    PhiloxStream stream{0x4C415936U};
    for (uint32_t internal = 1; internal <= kFewSlots + 6; ++internal) {
        for (const uint32_t external : ::fixy::FixedArray<uint32_t, 3>{0, 1, internal}) {
            for (uint32_t turn = 0; turn < 4; ++turn) {
                const Slots slots = draw_few_slots(stream, internal, external);
                crucible::test::expect_the_plain_plan(kTest, kAlloc, slots.view());
                CRUCIBLE_TEST_ASSERT(kTest, ends_at_once(slots.view()) == (internal <= kFewSlots));
            }
        }
    }
    ::fixy::check::pass(kTest, "  test_few_slots_take_no_table: PASSED\n");
}

// Each slot of these rounds meets most of the round.
void test_dense_rounds_take_one_list() {
    PhiloxStream stream{0x4C415931U};
    for (const Shape shape : ::fixy::FixedArray<Shape, 3>{
             Shape{.slots = 3000, .ops = 2304, .special = Special::staircase, .percent = 100},
             Shape{.slots = 2000, .ops = 300, .special = Special::whole, .percent = 100},
             Shape{.slots = 2000, .ops = 9000, .special = Special::one_place, .percent = 100}}) {
        const Work work = pack_beside_the_plain_plan(stream, shape, "dense round");
        CRUCIBLE_TEST_ASSERT(kTest, work.had_one_list && !work.had_cells);
        CRUCIBLE_TEST_ASSERT(kTest, work.sweeps == 0);
    }
    ::fixy::check::pass(kTest, "  test_dense_rounds_take_one_list: PASSED\n");
}

// A staircase over few cells of a long plan.  The slots meet a small part of the round in the mean, so
// the round begins with cells.  The slots with many turns go into the list, so the round stays in cells,
// and a search makes few sweeps in the mean.  With each stair in its cell, it makes some hundred.
void test_a_staircase_leaves_its_cells() {
    PhiloxStream stream{0x4C415932U};
    for (const uint32_t slots : ::fixy::FixedArray<uint32_t, 2>{1200, 3000}) {
        const Shape shape{.slots = slots, .ops = 60000, .special = Special::staircase, .percent = 45, .longest = 3};
        const Work work = pack_beside_the_plain_plan(stream, shape, "staircase in a long plan");
        CRUCIBLE_TEST_ASSERT(kTest, work.had_cells && !work.had_one_list);
        CRUCIBLE_TEST_ASSERT(kTest, work.sweeps <= uint64_t{slots} * 24);
    }
    ::fixy::check::pass(kTest, "  test_a_staircase_leaves_its_cells: PASSED\n");
}

// Half of a round on some stairs.  The first slots of the stairs stay in their cells, and each later one
// still climbs them in turns.  So the round ends its cells.  A round of 3,072 such slots does not, and the
// plain plan takes a time that grows with the square of the slots.
void test_a_round_of_stairs_ends_its_cells() {
    PhiloxStream stream{0x4C415937U};
    const Shape shape{
        .slots = 4096, .ops = 20000, .special = Special::long_from_its_stair, .percent = 50, .longest = 5, .stairs = 6};
    const Work work = pack_beside_the_plain_plan(stream, shape, "round of stairs");
    CRUCIBLE_TEST_ASSERT(kTest, work.had_cells && work.had_one_list);
    CRUCIBLE_TEST_ASSERT(kTest, work.sweeps <= bound_sweeps(shape.slots));
    ::fixy::check::pass(kTest, "  test_a_round_of_stairs_ends_its_cells: PASSED\n");
}

// The lowest offset from low on that the slots leave free over the life, by a walk that starts again
// behind each slot in the way.
[[nodiscard]] uint32_t find_room_plainly(::fixy::View<PlacedSlot const> slots, uint32_t low, uint32_t span,
                                         OpLife life) noexcept {
    for (bool has_moved = true; has_moved;) {
        has_moved = false;
        for (PlacedSlot const& slot : slots) {
            if (!crucible::plan_lives::lives_overlap(slot.life, life)) continue;
            if (slot.start >= low + span || slot.end <= low) continue;
            low = slot.end;
            has_moved = true;
        }
    }
    return low;
}

// Rounds in cells that go on with one list behind any count of placed slots.  Each slot gets the lowest
// free offset from zero on, in the cells and in the list.
void test_a_round_goes_on_with_one_list() {
    PhiloxStream stream{0x4C415934U};
    uint32_t rounds_in_cells = 0;
    constexpr uint32_t kSets = 60;
    for (uint32_t set = 0; set < kSets; ++set) {
        const Shape shape{.slots = 100 + stream.next_word() % 900,
                          .ops = 3000 + stream.next_word() % 60000,
                          .special = Special::staircase,
                          .percent = stream.next_word() % 60,
                          .longest = stream.next_word() % 40};
        const Slots slots = draw_slots(stream, shape);
        PlanShape lives{};
        for (TensorSlot const& slot : slots)
            lives.add(life_of(slot));
        const auto ids = ::fixy::mint_heap_array_written<uint32_t>(
            kAlloc, ::fixy::HeapCount<uint32_t>::of_width(shape.slots), [&shape](auto& lease) noexcept {
                for (uint32_t id = 0; id < shape.slots; ++id)
                    lease.put(id);
            });
        auto placed =
            ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<PlacedSlot>::of_width(shape.slots), PlacedSlot{});
        const auto place_each = [&slots, &placed](auto& search, uint32_t first, uint32_t end) noexcept {
            for (uint32_t id = first; id < end; ++id) {
                TensorSlot const& slot = *slots.get(id).expect("the round holds the slot");
                const uint32_t span = units_of(slot.nbytes);
                const uint32_t start = search.place(kAlloc, 0, span, life_of(slot)).expect(kMemory);
                const ::fixy::View<PlacedSlot const> before = placed.view().window(0, id).expect("the slots before");
                CRUCIBLE_TEST_ASSERT(kTest, start == find_room_plainly(before, 0, span, life_of(slot)));
                placed.set(id, PlacedSlot{.start = start, .end = start + span, .life = life_of(slot)});
            }
        };

        ::fixy::TakeNote note{};
        RoundRows rows{kAlloc, lives, note};
        CRUCIBLE_TEST_ASSERT(kTest, note.refusal().is_none());
        rows.begin_round(kAlloc, slots.view(), ids.view()).expect(kMemory);
        rounds_in_cells += rows.counts().is_one_list ? 0U : 1U;
        const uint32_t change = stream.next_word() % shape.slots;
        rows.with_search([&](auto& search) noexcept { place_each(search, 0, change); });
        rows.begin_list(kAlloc, shape.slots).expect(kMemory);
        rows.with_search([&](auto& search) noexcept {
            for (PlacedSlot const& slot : placed.view().window(0, change).expect("the slots before the change"))
                search.adopt(kAlloc, slot).expect(kMemory);
            place_each(search, change, shape.slots);
        });
    }
    CRUCIBLE_TEST_ASSERT(kTest, rounds_in_cells > kSets / 2);
    ::fixy::check::pass(kTest, "  test_a_round_goes_on_with_one_list: PASSED\n");
}

// Runs body on an empty list for count slots, and gives the pieces that the list took.
template <class Body>
[[nodiscard]] ::fixy::HeapArray<BlockPiece> run_on_a_list(uint32_t count, Body const& body) {
    const uint32_t blocks = count_most_blocks(count);
    auto pieces =
        ::fixy::mint_heap_array_with<BlockPiece>(kAlloc, ::fixy::HeapCount<BlockPiece>::of_width(count_pieces(blocks)),
                                                 [](auto /*position*/) noexcept { return BlockPiece{}; });
    auto heads = ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<BlockHead>::of_width(blocks), BlockHead{});
    return ::fixy::with_mut(std::move(pieces), [&](auto piece_run) noexcept {
        heads = ::fixy::with_mut(std::move(heads), [&](auto head_run) noexcept {
            PlacedBlocks list{std::move(piece_run), std::move(head_run), 0};
            body(list);
        });
    });
}

// A block opens behind a full one whose last slot ends far behind it.  The head of the block that opens states the
// reach of that slot too.  Else a search from the middle of the long slot passes both blocks.
void test_a_block_opens_behind_a_long_slot() {
    constexpr OpLife kFirstLife{.birth = 0, .death = 1};
    constexpr OpLife kSecondLife{.birth = 2, .death = 3};
    constexpr uint32_t kLongEnd = 10000;
    const auto pieces = run_on_a_list(kBlockRows + 1, [](auto& list) noexcept {
        for (uint32_t start = 0; start + 1 < kBlockRows; ++start)
            list.insert(kAlloc, PlacedSlot{.start = start, .end = start + 1, .life = kFirstLife}).expect(kMemory);
        list.insert(kAlloc, PlacedSlot{.start = kBlockRows - 1, .end = kLongEnd, .life = kFirstLife}).expect(kMemory);
        list.insert(kAlloc, PlacedSlot{.start = kBlockRows, .end = kBlockRows + 1, .life = kSecondLife})
            .expect(kMemory);
        CRUCIBLE_TEST_ASSERT(kTest, list.block_count() == 2);
        BlockPoint point{};
        CRUCIBLE_TEST_ASSERT(kTest, list.find_room(point, kLongEnd / 2, 1, kFirstLife) == kLongEnd);
    });
    CRUCIBLE_TEST_ASSERT(kTest, pieces.size() != 0);
    ::fixy::check::pass(kTest, "  test_a_block_opens_behind_a_long_slot: PASSED\n");
}

// The list alone, with sizes and starts in any order.  The packing gives the slots in the order of
// falling sizes, but the list promises its offsets for each order.
void test_one_list_beside_a_plain_walk() {
    PhiloxStream stream{0x4C415935U};
    for (uint32_t set = 0; set < 60; ++set) {
        const uint32_t count = 1 + stream.next_word() % 700;
        const uint32_t largest = set % 3 == 0 ? 3 : set % 3 == 1 ? 40 : 2000;
        const uint32_t ops = set % 2 == 0 ? 20 : 400;
        const uint32_t blocks = count_most_blocks(count);
        auto placed = ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<PlacedSlot>::of_width(count), PlacedSlot{});
        std::size_t used = 0;
        const auto pieces = run_on_a_list(count, [&](auto& list) noexcept {
            uint32_t highest = 0;
            for (uint32_t slot = 0; slot < count; ++slot) {
                const Life drawn = clamp_life(stream.next_word() % ops, stream.next_word() % 30, ops);
                const OpLife life{.birth = drawn.birth, .death = drawn.death};
                // A huge slot among small ones ends behind many blocks that start behind it.
                const bool is_huge = stream.next_word() % 150 == 0;
                const uint32_t span = (is_huge ? 20 * largest : 1) + stream.next_word() % largest;
                const ::fixy::View<PlacedSlot const> before = placed.view().window(0, slot).expect("the slots before");
                // The search goes on from its point with a higher offset, as a search over two lists does.
                // The offsets lie at each height of the list, also in the middle of a huge slot.
                BlockPoint point{};
                uint32_t start = 0;
                for (uint32_t turn = 0; turn < 3; ++turn) {
                    const uint32_t low = ::fixy::max(start, stream.next_word() % (highest + 1) / (3 - turn));
                    start = list.find_room(point, low, span, life);
                    CRUCIBLE_TEST_ASSERT(kTest, start == find_room_plainly(before, low, span, life));
                }
                // Half of the sets put a slot at any start.  Only then can a huge slot end behind a block
                // that starts behind it.
                if (set % 4 >= 2) start = stream.next_word() % (highest + 1);
                const PlacedSlot next{.start = start, .end = start + span, .life = life};
                list.insert(kAlloc, next).expect(kMemory);
                placed.set(slot, next);
                highest = ::fixy::max(highest, next.end);
            }
            used = list.block_count();
        });
        CRUCIBLE_TEST_ASSERT(kTest, used <= blocks);
        // The list holds the pieces of its blocks and no more.
        std::size_t opened = 0;
        std::size_t packs = 0;
        for (BlockPiece const& piece : pieces) {
            opened += piece.size() == 0 ? 0U : 1U;
            packs += piece.size();
        }
        CRUCIBLE_TEST_ASSERT(kTest, opened == ::fixy::div_ceil(used, std::size_t{kPieceBlocks}));
        CRUCIBLE_TEST_ASSERT(kTest, packs <= std::size_t{blocks} * kBlockPacks);
    }
    ::fixy::check::pass(kTest, "  test_one_list_beside_a_plain_walk: PASSED\n");
}

// Some far slots among many short lives, with sizes in one range.  The plan has few ops for its slots,
// so slots of the cells stand between the far slots, up to the last one.  The search of a far slot reads
// them in the list of the cells.
void test_far_slots_stand_among_the_cells() {
    PhiloxStream stream{0x4C415938U};
    for (uint32_t set = 0; set < 8; ++set) {
        const Shape shape{.slots = 600 + stream.next_word() % 1500,
                          .ops = 2300 + stream.next_word() % 1000,
                          .special = Special::whole,
                          .percent = 1 + set % 4,
                          .longest = 10 + stream.next_word() % 50,
                          .is_special_large = false};
        const Slots slots = draw_slots(stream, shape);
        crucible::test::expect_the_plain_plan(kTest, kAlloc, slots.view());
        const Work work = pack(slots.view());
        CRUCIBLE_TEST_ASSERT(kTest, work.had_cells && !work.had_one_list);
    }
    ::fixy::check::pass(kTest, "  test_far_slots_stand_among_the_cells: PASSED\n");
}

// Short lives alone, and short lives beside some slots in another shape.  The special slots are the
// largest, so they come first, and their turns must not take the cells from the many slots behind.
void test_sparse_rounds_stay_in_cells() {
    PhiloxStream stream{0x4C415933U};
    for (const Shape shape : ::fixy::FixedArray<Shape, 5>{
             Shape{.slots = 1000, .ops = 1000, .longest = 1}, Shape{.slots = 3000, .ops = 3000, .longest = 30},
             Shape{.slots = crucible::test::kPlanRoundSlots + 500, .ops = 40000, .longest = 20},
             Shape{.slots = 3000, .ops = 20000, .special = Special::whole, .percent = 10, .longest = 20},
             Shape{.slots = 6000, .ops = 60000, .special = Special::staircase, .percent = 3, .longest = 12}}) {
        const Work work = pack_beside_the_plain_plan(stream, shape, "sparse round");
        CRUCIBLE_TEST_ASSERT(kTest, work.had_cells && !work.had_one_list);
        CRUCIBLE_TEST_ASSERT(kTest, work.sweeps <= uint64_t{shape.slots} * 8);
    }
    ::fixy::check::pass(kTest, "  test_sparse_rounds_stay_in_cells: PASSED\n");
}

}  // namespace

int main() {
    ::crucible::test::TestPart part{};
    if (part.runs("sparse_rounds")) test_sparse_rounds_stay_in_cells();
    if (part.runs("dense_rounds")) test_dense_rounds_take_one_list();
    if (part.runs("other_cases")) {
        test_few_slots_take_no_table();
        test_a_staircase_leaves_its_cells();
        test_a_round_of_stairs_ends_its_cells();
        test_a_round_goes_on_with_one_list();
        test_far_slots_stand_among_the_cells();
        test_a_block_opens_behind_a_long_slot();
        test_one_list_beside_a_plain_walk();
    }
    part.expect_some();
    ::fixy::check::pass(kTest, "test_plan_layouts: all tests passed\n");
    return 0;
}
