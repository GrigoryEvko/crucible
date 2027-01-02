// A space of the large blocks (foundation/alloc/LargeSpace.h) beside a plain model of it.  The space has its table and no
// granules, because no function of it touches a byte of a block.  test_alloc_large_blocks.cpp holds the cases of the process.
//
//   - A block comes back at its last place while its note lives, also out of the middle of a hole.  After eight more free
//     blocks, the block stands at the start of the hole.  A note whose place has a different block gives no block.
//   - A note finds its place after its hole joined others, and after new blocks took the record that it names.
//   - The free blocks beside each other are one hole, and a block that no hole takes stands past the last one.
//   - The end of the space only grows.  A block stands in the last hole when that one is long enough and the lists hide it,
//     behind a shorter hole or behind a hole in a call, and the rest of that hole stays free.
//   - Takes, gives, blocks on the stack of the turn, and steps of the pass in a drawn order.  No granule has two owners.
//     After each step, the runs cover each granule up to the end of the space one time, no live block ends behind that end,
//     and the runs, the records, the lists, the entries and the bits agree with each other and with the model.
//   - A give makes a warm hole, a take there asks no bit, and a step of the purge ends that.
//   - A granule goes back at the earliest in the pass after the one of its give, and it has no frame after the second pass.
//   - The pass ends also when a step stops at the end of the space and a take then covers that place.
//   - A place that a take found and that no block used goes back with no note, so the next take asks for its frames.
//   - A granule of a call goes to no block.  A refused call keeps the frames, and the next pass asks again.
//   - A space of 1 TiB ends: the last block fits, and the next one gets no place.
//   - Long blocks that live together have different starts modulo 256 MiB, past the last block and in a hole.  The granules
//     between them have no frame, and a hole serves as many blocks as before.
//   - The turn has one holder, and the turn of a parent process is lost for its child.
//   - The old runs of a block are the ones with a frame, and more of them than the list holds become one run.
//
// The cases of a known order count in units of kFewestGranules granules, the shortest block.  The unit 0 holds no block, so
// the first block starts at the unit 1.

#include <foundation/alloc/LargeSpace.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include "../under_thread_sanitizer.h"
#include "large_space_table.h"
#include "philox_stream.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::crucible::test::PhiloxStream;
using ::crucible::test::take_granules;
using Table = ::crucible::test::SpaceTableMemory;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using alloc::GranuleRun;
using alloc::LargeSpace;
using alloc::PassEnd;

// The marks of a process and of the child of its fork.
constexpr alloc::TurnMark kOwnMark = alloc::mark_of_process(0);
constexpr alloc::TurnMark kChildMark = alloc::mark_of_process(1);

constexpr std::uint32_t kUnit = alloc::kFewestGranules;

[[nodiscard]] constexpr GranuleRun units(std::uint32_t first, std::uint32_t count) noexcept {
    return GranuleRun{first * kUnit, count * kUnit};
}

[[nodiscard]] GranuleRun take(LargeSpace& space, std::uint32_t count) noexcept {
    return take_granules(space, count * kUnit);
}

// Runs the pass to its end and gives back the granules of each call, in units.
[[nodiscard]] std::uint32_t run_pass(LargeSpace& space) noexcept {
    std::uint32_t returned = 0;
    space.start_pass();
    for (PassEnd end = PassEnd::goes_on; end == PassEnd::goes_on;) {
        end = space.step_pass(512);
        for (GranuleRun const& run : space.runs_in_call())
            returned += run.count;
        space.end_call([](std::size_t) noexcept { return false; });
    }
    return returned / kUnit;
}
[[nodiscard]] std::uint32_t framed_units(LargeSpace const& space) noexcept {
    return space.census().framed_granules / kUnit;
}

void block_comes_back_at_its_place(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const low = take(space, 10);
    GranuleRun const middle = take(space, 5);
    GranuleRun const wall = take(space, 3);
    CRUCIBLE_TEST_ASSERT(test, low == units(1, 10) && middle == units(11, 5) && wall == units(16, 3));
    space.give(low);
    space.give(middle);
    CRUCIBLE_TEST_ASSERT(test, space.census().holes == 1 && space.census().free_granules == 15 * kUnit);
    // The note finds the last place, and with no note the block stands at the start of the hole.
    CRUCIBLE_TEST_ASSERT(test, take(space, 5) == middle);
    CRUCIBLE_TEST_ASSERT(test, take(space, 4) == units(1, 4));
    // The note of the ten units is there, but four of them have an owner now.
    CRUCIBLE_TEST_ASSERT(test, take(space, 10) == units(19, 10));
    space.give(units(1, 4));
    space.give(middle);
    // The notes of eight more free blocks replace the one of the middle block.
    for (std::uint32_t note = 0; note < alloc::kKeptNotes; ++note) {
        // Each block is longer than the hole of the last one, which has at most two free units beside it.
        GranuleRun const other = take(space, 20 + 3 * note);
        // No hole holds the block behind it, so it keeps the free blocks apart.
        std::uint32_t const behind = take(space, 100).first;
        CRUCIBLE_TEST_ASSERT(test, behind >= other.end() && behind <= other.end() + 2 * kUnit);
        space.give(other);
    }
    CRUCIBLE_TEST_ASSERT(test, take(space, 5) == units(1, 5));
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole);
    pass(test, "  block_comes_back_at_its_place: PASSED\n");
}

// Seven blocks go back one after the other, and each give joins a hole with the ones before it.  So the records that the
// first notes name go away, and new blocks take them.  Each block still comes back at its place.
void note_finds_its_place_behind_other_records(TestRunnerCtx const& test) {
    constexpr std::uint32_t kBlocks = 7;
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    core::FixedArray<GranuleRun, kBlocks> blocks{};
    for (core::Index<kBlocks> const at : core::IndexRange<kBlocks>{})
        blocks.set(at, take(space, 10 + core::wrapping_narrow<std::uint32_t>(at.raw())));
    GranuleRun const wall = take(space, 2);
    for (std::size_t const at : core::FixedArray<std::size_t, kBlocks>{5, 3, 1, 6, 4, 2, 0}) {
        space.give(blocks.at(core::Index<kBlocks>::check(at).expect("a place of the list")));
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole);
    }
    CRUCIBLE_TEST_ASSERT(test, space.census().holes == 1 && space.census().blocks == 1);
    for (std::size_t const at : core::FixedArray<std::size_t, kBlocks>{3, 0, 6, 2, 5, 1, 4}) {
        GranuleRun const block = blocks.at(core::Index<kBlocks>::check(at).expect("a place of the list"));
        CRUCIBLE_TEST_ASSERT(test, take_granules(space, block.count) == block && space.census().is_whole);
    }
    CRUCIBLE_TEST_ASSERT(test, space.census().holes == 0 && space.top() == wall.end());
    pass(test, "  note_finds_its_place_behind_other_records: PASSED\n");
}

// Two free blocks of one count each have a note.  The first take uses the note of the last one, and the second take uses the
// other note.  With no note, the block would stand at the start of its hole.
void each_note_serves_one_block(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const front = take(space, 6);
    GranuleRun const low = take(space, 7);
    static_cast<void>(take(space, 1));
    GranuleRun const high = take(space, 7);
    static_cast<void>(take(space, 1));
    space.give(front);
    space.give(low);
    space.give(high);
    CRUCIBLE_TEST_ASSERT(test, take(space, 7) == high && take(space, 7) == low && space.census().is_whole);
    pass(test, "  each_note_serves_one_block: PASSED\n");
}

// The hole at the end is in the list of its count behind a shorter one, so the lists do not show it.
void last_hole_serves_behind_a_short_one(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const short_one = take(space, 64);
    GranuleRun const wall = take(space, 5);
    GranuleRun const low = take(space, 67);
    GranuleRun const small = take(space, 4);
    std::uint32_t const top = space.top();
    CRUCIBLE_TEST_ASSERT(test, wall.end() == low.first && low.end() == small.first && small.end() == top);
    space.give(low);
    space.give(small);
    space.give(short_one);
    // The hole of 71 units serves the block, and its last granules stay free.
    CRUCIBLE_TEST_ASSERT(test, take(space, 66) == (GranuleRun{low.first, 66 * kUnit}) && space.top() == top);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().free_granules == (64 + 5) * kUnit);
    CRUCIBLE_TEST_ASSERT(test, take(space, 4) == small);
    CRUCIBLE_TEST_ASSERT(test, take(space, 90) == (GranuleRun{top, 90 * kUnit}) && space.top() == top + 90 * kUnit);
    CRUCIBLE_TEST_ASSERT(test, space.holds_block(small) && space.census().is_whole && space.census().blocks == 4);
    pass(test, "  last_hole_serves_behind_a_short_one: PASSED\n");
}

void last_hole_serves_behind_one_in_a_call(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const called = take(space, 100);
    GranuleRun const wall = take(space, 2);
    GranuleRun const last = take(space, 100);
    std::uint32_t const top = space.top();
    space.give(last);
    space.give(called);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(4 * kUnit) == PassEnd::goes_on);
    CRUCIBLE_TEST_ASSERT(test, *space.runs_in_call().begin() == units(1, 4));
    CRUCIBLE_TEST_ASSERT(test, take(space, 99) == (GranuleRun{wall.end(), 99 * kUnit}) && space.top() == top);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().free_granules == 101 * kUnit);
    pass(test, "  last_hole_serves_behind_one_in_a_call: PASSED\n");
}

void granule_waits_two_passes(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const idle = take(space, 30);
    GranuleRun const busy = take(space, 20);
    GranuleRun const wall = take(space, 1);
    static_cast<void>(wall);
    space.give(idle);
    space.give(busy);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    // The take of the period keeps the frames of the busy block.
    CRUCIBLE_TEST_ASSERT(test, take(space, 20) == busy);
    space.give(busy);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 30 && framed_units(space) == 21);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 20 && framed_units(space) == 1);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && space.census().is_whole);
    pass(test, "  granule_waits_two_passes: PASSED\n");
}

// The first step looks at the granules before the first block and at 63 runs, and the last one of them ends at the end of the
// space.  So the pass stands there, and the next block starts in the hole before it.
void pass_ends_behind_a_longer_last_block(TestRunnerCtx const& test) {
    constexpr std::uint32_t kRuns = 63;
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    for (std::uint32_t run = 0; run < kRuns; ++run)
        static_cast<void>(take(space, 3));
    for (std::uint32_t run = 0; run < kRuns; run += 2)
        space.give(units(1 + 3 * run, 3));
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(512) == PassEnd::goes_on && space.top() == units(1, 3 * kRuns).end());
    CRUCIBLE_TEST_ASSERT(test, take(space, 9) == units(1 + 3 * (kRuns - 1), 9) && space.census().is_whole);
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(512) == PassEnd::through);
    // The other free granules waited for one pass, and the second one takes them.
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 3 * (kRuns / 2) && space.census().is_whole);
    pass(test, "  pass_ends_behind_a_longer_last_block: PASSED\n");
}

// The pass that starts with the space sees the blocks that come before its first step, so the next one returns them.
void first_pass_sees_later_blocks(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    space.give(take(space, 6));
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(512) == PassEnd::through && space.runs_in_call().size() == 0);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 6 && framed_units(space) == 0 && space.census().is_whole);
    pass(test, "  first_pass_sees_later_blocks: PASSED\n");
}

// The pass stands in a hole when a give joins that hole with the one before it.
void pass_goes_on_in_a_joined_hole(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const low = take(space, 4);
    GranuleRun const middle = take(space, 4);
    GranuleRun const high = take(space, 40);
    GranuleRun const wall = take(space, 1);
    space.give(low);
    space.give(high);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(6 * kUnit) == PassEnd::goes_on && space.runs_in_call().size() == 2);
    space.end_call([](std::size_t) noexcept { return false; });
    // The step stopped behind two units of the high hole, and this give makes one hole of the three runs.
    space.give(middle);
    CRUCIBLE_TEST_ASSERT(test, space.census().holes == 1 && space.census().is_whole);
    std::uint32_t returned = 0;
    for (PassEnd end = PassEnd::goes_on; end == PassEnd::goes_on;) {
        end = space.step_pass(512);
        for (GranuleRun const& run : space.runs_in_call())
            returned += run.count;
        space.end_call([](std::size_t) noexcept { return false; });
    }
    CRUCIBLE_TEST_ASSERT(test, returned == 38 * kUnit && framed_units(space) == 4 + 1);
    CRUCIBLE_TEST_ASSERT(test, space.holds_block(wall) && space.census().is_whole);
    pass(test, "  pass_goes_on_in_a_joined_hole: PASSED\n");
}

// A block with no note stands in a hole whose granules all have frames, and then the short take ends with no look at them.
void warm_hole_needs_no_bits(TestRunnerCtx const& test) {
    using alloc::ShortEnd;
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const low = take(space, 20);
    GranuleRun const high = take(space, 20);
    GranuleRun const wall = take(space, 1);
    space.give(low);
    space.give(high);
    alloc::ShortTake const warm = space.take_short(30 * kUnit, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, warm.end == ShortEnd::owned && warm.first == low.first && space.census().is_whole);
    space.give(units(1, 30));
    // The step ages each granule of the hole.  A note of before does not help, and the take clears the ages.
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    alloc::ShortTake const aged = space.take_short(30 * kUnit, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, aged.end == ShortEnd::placed);
    alloc::NoOldRuns old{};
    CRUCIBLE_TEST_ASSERT(test, space.note_frames(space.place_of(aged), old).fresh == 0);
    space.end_turn();
    space.give(units(1, 30));
    // The rest of the hole is aged, so the hole is not warm, but the note came after the step.
    alloc::ShortTake const noted = space.take_short(30 * kUnit, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, noted.end == ShortEnd::owned && space.census().is_whole);
    space.give(units(1, 30));
    CRUCIBLE_TEST_ASSERT(test, space.take_short(35 * kUnit, kOwnMark).end == ShortEnd::placed);
    CRUCIBLE_TEST_ASSERT(test, space.holds_block(wall));
    pass(test, "  warm_hole_needs_no_bits: PASSED\n");
}

void unused_place_gets_no_note(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const block = take(space, 10);
    GranuleRun const wall = take(space, 11);
    space.give(block);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && run_pass(space) == 10);
    // A thread looks at the place and does not use it, because no granule of it has a frame.
    alloc::FreePlace refused = space.take(block.count);
    CRUCIBLE_TEST_ASSERT(test, refused.first() == block.first && space.count_frames(refused) == 0);
    // A run with no granule can stand in the middle of a word.
    CRUCIBLE_TEST_ASSERT(test, space.count_frames(alloc::GranuleRun{block.first + 1, 0}) == 0);
    space.put_back(std::move(refused));
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().free_granules == block.count);
    // The next take of the count must ask the bits, and each granule gets its frame bit.
    alloc::ShortTake const next = space.take_short(block.count, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, next.end == alloc::ShortEnd::placed && next.first == block.first);
    alloc::OldRuns old{};
    CRUCIBLE_TEST_ASSERT(test, space.note_frames(space.place_of(next), old).fresh == block.count);
    space.end_turn();
    std::uint32_t old_granules = 0;
    old.each([&old_granules](GranuleRun run) noexcept { old_granules += run.count; });
    CRUCIBLE_TEST_ASSERT(test, old_granules == 0 && space.census().is_whole);
    CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == wall.count + block.count);
    pass(test, "  unused_place_gets_no_note: PASSED\n");
}

void granule_of_a_call_goes_to_no_block(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const block = take(space, 100);
    GranuleRun const wall = take(space, 2);
    space.give(block);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(4 * kUnit) == PassEnd::goes_on);
    CRUCIBLE_TEST_ASSERT(test, space.runs_in_call().size() == 1);
    CRUCIBLE_TEST_ASSERT(test, *space.runs_in_call().begin() == units(1, 4));
    // The note and the hole name granules of the call, so the block stands past the last one.
    CRUCIBLE_TEST_ASSERT(test, take(space, 100) == (GranuleRun{wall.end(), 100 * kUnit}));
    CRUCIBLE_TEST_ASSERT(test, take(space, 7) == (GranuleRun{wall.end() + 100 * kUnit, 7 * kUnit}));
    // The hole keeps its place in the lists: after the call, the same take gets its start.
    space.end_call([](std::size_t) noexcept { return true; });
    CRUCIBLE_TEST_ASSERT(test, framed_units(space) == 209);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 100 && framed_units(space) == 109);
    CRUCIBLE_TEST_ASSERT(test, take(space, 8) == units(1, 8) && space.census().is_whole);
    pass(test, "  granule_of_a_call_goes_to_no_block: PASSED\n");
}

void short_take_tells_what_is_left(TestRunnerCtx const& test) {
    using alloc::ShortEnd;
    constexpr std::uint32_t kCount = 9 * kUnit;
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const block = take(space, 9);
    GranuleRun const wall = take(space, 2);
    // Each end but owned and busy leaves the turn to the caller.
    CRUCIBLE_TEST_ASSERT(test, space.take_short(kCount, kOwnMark).end == ShortEnd::missed);
    CRUCIBLE_TEST_ASSERT(test, space.take_short(kCount, kOwnMark).end == ShortEnd::busy);
    // A give in the turn of a different thread puts the block onto the stack.
    CRUCIBLE_TEST_ASSERT(test, space.try_give(block, kOwnMark) && !space.try_give(block, kOwnMark));
    CRUCIBLE_TEST_ASSERT(test, space.census().returned == 1 && space.census().blocks == 1);
    space.end_turn();
    CRUCIBLE_TEST_ASSERT(test, space.take_short(kCount, kOwnMark).end == ShortEnd::returned);
    space.drain();
    space.end_turn();
    // The place of the block kept its frames, and the turn ends with the take.
    alloc::ShortTake const same = space.take_short(kCount, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, same.end == ShortEnd::owned && same.first == block.first && space.has_free_turn());
    CRUCIBLE_TEST_ASSERT(test, space.holds_block(block) && space.block_at(block.first) == block);
    // A run with another count, one inside of the block, the first granules and one past the last block are no blocks, and
    // the space stays as it is.
    for (GranuleRun const wrong : core::FixedArray<GranuleRun, 6>{
             GranuleRun{block.first, kCount - 1}, GranuleRun{block.first + 1, kCount - 1}, units(2, 9), units(0, 1),
             GranuleRun{wall.end(), kUnit}, GranuleRun{wall.end() - 1, kUnit}}) {
        CRUCIBLE_TEST_ASSERT(test, !space.try_give(wrong, kOwnMark) && !space.holds_block(wrong));
    }
    CRUCIBLE_TEST_ASSERT(test, space.block_at(block.first + 1).is_empty() && space.block_at(wall.end()).is_empty());
    CRUCIBLE_TEST_ASSERT(test, space.try_give(block, kOwnMark) && space.has_free_turn());
    // A step of the purge ages the place, so the caller must ask its bits.
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    alloc::ShortTake const aged = space.take_short(kCount, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, aged.end == ShortEnd::placed && aged.first == block.first && !space.has_free_turn());
    alloc::NoOldRuns old{};
    alloc::NewBlock const taken = space.note_frames(space.place_of(aged), old);
    CRUCIBLE_TEST_ASSERT(test, taken.run == block && taken.fresh == 0);
    space.end_turn();
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().blocks == 2);
    // The marks of 40 and of 168 granules are the same, and the counts decide.
    GranuleRun const small = take_granules(space, 40);
    GranuleRun const large = take_granules(space, 168);
    CRUCIBLE_TEST_ASSERT(test, space.try_give(small, kOwnMark) && space.try_give(large, kOwnMark));
    alloc::ShortTake const older = space.take_short(40, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, older.end == ShortEnd::owned && older.first == small.first);
    CRUCIBLE_TEST_ASSERT(test, space.take_short(168, kOwnMark).first == large.first && space.census().is_whole);
    pass(test, "  short_take_tells_what_is_left: PASSED\n");
}

void open_place_needs_no_call(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    CRUCIBLE_TEST_ASSERT(test, space.take_open(kUnit).is_empty());
    space.raise_open_end(units(1, 100).end());
    CRUCIBLE_TEST_ASSERT(test, space.take_open(50 * kUnit).first() == units(1, 50).first);
    CRUCIBLE_TEST_ASSERT(test, space.take_open(51 * kUnit).is_empty() && space.top() == units(1, 50).end());
    // The last block ends where the open granules end.
    CRUCIBLE_TEST_ASSERT(test, space.take_open(50 * kUnit).first() == units(51, 50).first);
    CRUCIBLE_TEST_ASSERT(test, space.take_open(kUnit).is_empty() && space.top() == space.open_end());
    pass(test, "  open_place_needs_no_call: PASSED\n");
}

// The frames for a chunk: the granules leave their hole at a whole count of themselves, and they come back with no frame.
void frames_of_a_hole_go_away(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const block = take_granules(space, 100);
    GranuleRun const wall = take_granules(space, 40);
    CRUCIBLE_TEST_ASSERT(test, space.take_framed(kUnit).is_empty());
    space.give(block);
    for (std::uint32_t const first : core::FixedArray<std::uint32_t, 3>{1, 2, 3}) {
        alloc::FreePlace place = space.take_framed(kUnit);
        CRUCIBLE_TEST_ASSERT(test, place.first() == units(first, 1).first && space.holds_block(units(first, 1)));
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().blocks == 2);
        space.give_unframed(std::move(place));
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().holes == 1);
    }
    CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == 140 - 96 && space.take_framed(kUnit).is_empty());
    // The note still names the place, and its take must ask the bits.
    alloc::ShortTake const again = space.take_short(100, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, again.end == alloc::ShortEnd::placed && again.first == block.first);
    alloc::NoOldRuns old{};
    CRUCIBLE_TEST_ASSERT(test, space.note_frames(space.place_of(again), old).fresh == 96);
    space.end_turn();
    // Granules of a call of the purge stay in their hole.
    space.give(block);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(65) == PassEnd::goes_on && space.runs_in_call().size() == 1);
    CRUCIBLE_TEST_ASSERT(test, space.take_framed(kUnit).is_empty() && wall.first == block.end());
    pass(test, "  frames_of_a_hole_go_away: PASSED\n");
}

// A space of 19 units gives frames while at least 10 of them are free.
// A take leaves ten granules of a long hole, and they are still in the list of the long one.  The search of a chunk begins at
// the lists of the longest holes, and it goes on behind that short hole.
void chunk_looks_behind_a_shorter_hole(TestRunnerCtx const& test) {
    constexpr std::size_t kHoles = 8;
    constexpr std::uint32_t kRest = 10;
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const longest = take(space, 4);
    static_cast<void>(take(space, 1));
    core::FixedArray<GranuleRun, kHoles> blocks{};
    for (core::Index<kHoles> const at : core::IndexRange<kHoles>{}) {
        blocks.set(at, take(space, 2));
        static_cast<void>(take(space, 1));
    }
    space.give(longest);
    for (GranuleRun const& block : blocks)
        space.give(block);
    CRUCIBLE_TEST_ASSERT(test, take_granules(space, longest.count - kRest).first == longest.first);
    alloc::FreePlace place = space.take_framed(kUnit);
    CRUCIBLE_TEST_ASSERT(test, !place.is_empty() && place.first() > longest.end() && space.census().is_whole);
    space.give_unframed(std::move(place));
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole);
    pass(test, "  chunk_looks_behind_a_shorter_hole: PASSED\n");
}

void busy_space_keeps_its_frames(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    GranuleRun const low = take(space, 9);
    GranuleRun const middle = take(space, 1);
    GranuleRun const high = take(space, 9);
    CRUCIBLE_TEST_ASSERT(test, space.top() == 20 * kUnit);
    space.give(low);
    CRUCIBLE_TEST_ASSERT(test, space.take_framed(kUnit).is_empty());
    space.give(middle);
    alloc::FreePlace place = space.take_framed(kUnit);
    CRUCIBLE_TEST_ASSERT(test, place.first() == kUnit && space.take_framed(kUnit).is_empty());
    space.give_unframed(std::move(place));
    space.give(high);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.take_framed(kUnit).first() == 2 * kUnit);
    pass(test, "  busy_space_keeps_its_frames: PASSED\n");
}

constexpr std::uint32_t kModelGranules = 65536;
using ModelIndex = core::Index<kModelGranules>;

// The facts of a granule by hand.
struct GranuleFacts final {
    // The number of the block, or 0.
    std::uint32_t owner = 0;
    // The pass that ran, or that ended last, at the give of the granule.
    std::uint32_t given_in = 0;
    std::uint32_t has_frame = 0;
};

class Model final {
public:
    void take(TestRunnerCtx const& test, GranuleRun run, std::uint32_t name) noexcept {
        each_(run, [&](GranuleFacts& granule) noexcept {
            CRUCIBLE_TEST_ASSERT(test, granule.owner == 0);
            granule.owner = name;
            set_frame_(granule, 1);
        });
    }
    void give(TestRunnerCtx const& test, GranuleRun run, std::uint32_t name, std::uint32_t pass) noexcept {
        each_(run, [&](GranuleFacts& granule) noexcept {
            CRUCIBLE_TEST_ASSERT(test, granule.owner == name);
            granule.owner = 0;
            granule.given_in = pass;
        });
    }
    // The kernel takes the frames of the run in the pass.
    void end_frames(TestRunnerCtx const& test, GranuleRun run, std::uint32_t pass) noexcept {
        each_(run, [&](GranuleFacts& granule) noexcept {
            CRUCIBLE_TEST_ASSERT(test, granule.owner == 0 && granule.has_frame != 0 && granule.given_in < pass);
            set_frame_(granule, 0);
        });
    }
    // A chunk gets the frames of the run.
    void move_frames(TestRunnerCtx const& test, GranuleRun run) noexcept {
        each_(run, [&](GranuleFacts& granule) noexcept {
            CRUCIBLE_TEST_ASSERT(test, granule.owner == 0 && granule.has_frame != 0);
            set_frame_(granule, 0);
        });
    }
    // The kernel refused to move the frames of the run in the pass.  The granules were a block for that time, so they wait
    // as after a give.
    void refuse_move(TestRunnerCtx const& test, GranuleRun run, std::uint32_t pass) noexcept {
        each_(run, [&](GranuleFacts& granule) noexcept {
            CRUCIBLE_TEST_ASSERT(test, granule.owner == 0 && granule.has_frame != 0);
            granule.given_in = pass;
        });
    }
    // At the end of a pass, each granule that was free for the whole pass and the one before it has no frame.
    void check_end_of_pass(TestRunnerCtx const& test, std::uint32_t top, std::uint32_t pass) noexcept {
        each_(GranuleRun{0, top}, [&](GranuleFacts const& granule) noexcept {
            CRUCIBLE_TEST_ASSERT(test, granule.owner != 0 || granule.has_frame == 0 || granule.given_in + 2 > pass);
        });
    }
    [[nodiscard]] std::uint32_t count_frames() const noexcept { return frames_; }

private:
    template <class Body>
    void each_(GranuleRun run, Body const& body) noexcept {
        for (std::uint32_t at = run.first; at != run.end(); ++at) {
            ModelIndex const granule = ModelIndex::check(at).expect("the drawn blocks stay in the model");
            GranuleFacts facts = granules_.at(granule);
            body(facts);
            granules_.set(granule, facts);
        }
    }
    void set_frame_(GranuleFacts& granule, std::uint32_t frame) noexcept {
        frames_ += frame - granule.has_frame;
        granule.has_frame = frame;
    }

    core::FixedArray<GranuleFacts, kModelGranules> granules_{};
    std::uint32_t frames_ = 0;
};

struct Live final {
    GranuleRun run{};
    std::uint32_t name = 0;
};
constexpr std::size_t kMostLive = 90;

// Some live blocks in no order.
class LiveBlocks final {
public:
    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    void add(Live const& block) noexcept {
        blocks_.set(core::Index<kMostLive>::check(count_).expect("the caller asked if the list is full"), block);
        ++count_;
    }
    [[nodiscard]] Live remove(std::size_t draw) noexcept {
        auto const at = core::Index<kMostLive>::check(draw % count_).expect("the list holds a block");
        Live const taken = blocks_.at(at);
        --count_;
        blocks_.set(at, blocks_.at(core::Index<kMostLive>::check(count_).expect("the list held a block")));
        return taken;
    }
    // The end of the block with the largest address.  Complexity: O(n) for n blocks.
    [[nodiscard]] std::uint32_t last_end() const noexcept {
        std::uint32_t end = 0;
        for (std::size_t at = 0; at < count_; ++at)
            end = core::max(end, blocks_.at(core::Index<kMostLive>::check(at).expect("a place of the list")).run.end());
        return end;
    }

private:
    core::FixedArray<Live, kMostLive> blocks_{};
    std::size_t count_ = 0;
};

// A drawn count of one of three kinds.  Some counts come again and again, so notes find blocks.  Some are far apart.  And
// some have one list with each other, so a hole of that list can be too short for a block while a later one is not.
[[nodiscard]] std::uint32_t draw_count(PhiloxStream& draws) noexcept {
    std::uint32_t const kind = draws.next_word() % 4;
    if (kind < 2) return kUnit + draws.next_word() % 5;
    return kind == 2 ? kUnit + draws.next_word() % 600 : 512 + draws.next_word() % 64;
}

// A space beside its model, with the live blocks of the two.
class CheckedSpace final {
public:
    CheckedSpace() noexcept { space_.start(units(0, 1), table_.place()); }
    CheckedSpace(CheckedSpace const&) = delete("the space holds the address of the table");
    CheckedSpace& operator=(CheckedSpace const&) = delete("the space holds the address of the table");

    [[nodiscard]] bool has_room() const noexcept { return live_.size() < kMostDrawn; }
    [[nodiscard]] bool has_block() const noexcept { return live_.size() != 0; }

    enum class Take : std::uint8_t {
        short_first,
        whole,
    };
    // The space holds at most the sum of the live blocks and the holes between them, which stays in the model.
    GranuleRun take_block(TestRunnerCtx const& test, std::uint32_t count, Take way) noexcept {
        alloc::ShortTake const same =
            way == Take::short_first ? space_.take_short(count, kOwnMark) : alloc::ShortTake{};
        GranuleRun run{same.first, count};
        if (same.end == alloc::ShortEnd::owned) {
            ++short_takes_;
        } else {
            if (same.end == alloc::ShortEnd::placed) {
                alloc::NoOldRuns old{};
                static_cast<void>(space_.note_frames(space_.place_of(same), old));
            } else {
                drain();
                run = take_granules(space_, count);
            }
            if (same.end != alloc::ShortEnd::busy) space_.end_turn();
        }
        CRUCIBLE_TEST_ASSERT(test, run.count == count && space_.has_free_turn());
        model_->take(test, run, ++name_);
        live_.add(Live{run, name_});
        return run;
    }

    enum class Give : std::uint8_t {
        whole,
        with_the_turn,
        onto_the_stack,
    };
    void give_block(TestRunnerCtx const& test, std::size_t draw, Give way) noexcept {
        Live const block = live_.remove(draw);
        CRUCIBLE_TEST_ASSERT(test, space_.holds_block(block.run));
        model_->give(test, block.run, block.name, pass_number_);
        switch (way) {
            case Give::whole:
                CRUCIBLE_TEST_ASSERT(test, space_.try_give(block.run, kOwnMark) && space_.has_free_turn());
                pushed_ = 0;
                break;
            case Give::with_the_turn:
                space_.give(block.run);
                break;
            case Give::onto_the_stack:
                space_.push(block.run);
                ++pushed_;
                break;
            default:
                core::unreachable();
        }
        CRUCIBLE_TEST_ASSERT(test, !space_.holds_block(block.run));
    }

    enum class Move : std::uint8_t {
        done,
        refused,
    };
    void move_frames(TestRunnerCtx const& test, std::uint32_t count, Move move) noexcept {
        drain();
        alloc::FreePlace place = space_.take_framed(count);
        if (place.is_empty()) return;
        GranuleRun const run{place.first(), count};
        CRUCIBLE_TEST_ASSERT(test, run.first % run.count == 0 && space_.holds_block(run));
        if (move == Move::refused) {
            model_->refuse_move(test, run, pass_number_);
            space_.put_back(std::move(place));
        } else {
            model_->move_frames(test, run);
            space_.give_unframed(std::move(place));
            ++moves_;
        }
    }
    // A thread of another node looks at a place and does not use it.
    void refuse_place(std::uint32_t count) noexcept {
        drain();
        alloc::FreePlace place = space_.take(count);
        if (place.is_empty()) return;
        space_.put_back(std::move(place));
        ++refusals_;
    }
    void step_pass(TestRunnerCtx const& test, std::uint32_t most) noexcept {
        drain();
        PassEnd const end = space_.step_pass(most);
        for (GranuleRun const& run : space_.runs_in_call())
            model_->end_frames(test, run, pass_number_);
        space_.end_call([](std::size_t) noexcept { return false; });
        if (end != PassEnd::through) return;
        model_->check_end_of_pass(test, space_.top(), pass_number_);
        space_.start_pass();
        ++pass_number_;
    }

    // Two holes of one list with a wall between them, and no other hole.  The longer one ends at the end of the space, and
    // the shorter one is too short for the next block.
    void take_behind_a_short_hole(TestRunnerCtx const& test, PhiloxStream& draws) noexcept {
        std::uint32_t const bits = 2 + draws.next_word() % 5;
        std::uint32_t const width = std::uint32_t{1} << bits;
        std::uint32_t const low = (8 + draws.next_word() % 8) << bits;
        std::uint32_t const less = low + draws.next_word() % (width - 2);
        std::uint32_t const count = less + 1 + draws.next_word() % (low + width - 2 - less);
        std::uint32_t const more = count + 1 + draws.next_word() % (low + width - 1 - count);
        std::uint32_t const between = kUnit + draws.next_word() % 7;
        take_all_but(test, less + between + more);
        std::size_t const at_short = live_.size();
        GranuleRun const short_one = take_block(test, less, Take::whole);
        GranuleRun const wall = take_block(test, between, Take::whole);
        GranuleRun const long_one = take_block(test, more, Take::whole);
        std::uint32_t const top = space_.top();
        CRUCIBLE_TEST_ASSERT(test, short_one.end() == wall.first && wall.end() == long_one.first);
        CRUCIBLE_TEST_ASSERT(test, long_one.end() == top);
        give_block(test, at_short + 2, Give::with_the_turn);
        give_block(test, at_short, Give::with_the_turn);
        Take const way = draws.next_word() % 2 == 0 ? Take::short_first : Take::whole;
        CRUCIBLE_TEST_ASSERT(test, take_block(test, count, way).first == long_one.first && space_.top() == top);
        give_block(test, 0, Give::whole);
    }

    // One step of a pass looks at 63 runs, and the last one of them is a hole at the end of the space.  Then the next block
    // takes that hole and the granules behind it, and the pass must end.
    void take_behind_a_stopped_pass(TestRunnerCtx const& test, PhiloxStream& draws) noexcept {
        constexpr std::uint32_t kRunsOfStep = 63;
        constexpr std::uint32_t kCount = 35;
        take_all_but(test, (kRunsOfStep - 1) * kCount);
        while (live_.size() != kRunsOfStep)
            static_cast<void>(take_block(test, kCount, Take::whole));
        std::uint32_t const top = space_.top();
        for (std::uint32_t const pass = pass_number_; pass_number_ == pass;)
            step_pass(test, kRunsOfStep);
        // The place of a block that leaves the list goes to the last one, so the gives begin with the last place.
        for (std::uint32_t run = kRunsOfStep - 1; run != 0; run -= 2)
            give_block(test, run, Give::with_the_turn);
        std::uint32_t const pass = pass_number_;
        step_pass(test, kRunsOfStep);
        CRUCIBLE_TEST_ASSERT(test, pass_number_ == pass);
        GranuleRun const block = take_block(test, kCount + 1 + draws.next_word() % 90, Take::whole);
        CRUCIBLE_TEST_ASSERT(test, block.first == top - kCount && block.end() == space_.top());
        step_pass(test, kRunsOfStep);
        CRUCIBLE_TEST_ASSERT(test, pass_number_ == pass + 1);
        give_block(test, 0, Give::whole);
    }

    // The runs cover each granule up to the end of the space one time, and no live block ends behind it.
    void check(TestRunnerCtx const& test) const noexcept {
        LargeSpace::Census const census = space_.census();
        CRUCIBLE_TEST_ASSERT(test, census.is_whole && census.blocks == live_.size() && census.returned == pushed_);
        CRUCIBLE_TEST_ASSERT(test, live_.last_end() <= space_.top());
        CRUCIBLE_TEST_ASSERT(test, census.framed_granules == model_->count_frames());
    }
    void end_each_block(TestRunnerCtx const& test) noexcept {
        while (live_.size() != 0)
            give_block(test, 0, Give::with_the_turn);
        drain();
        CRUCIBLE_TEST_ASSERT(test, space_.census().blocks == 0 && space_.census().holes <= 1);
    }
    void check_counts(TestRunnerCtx const& test) const noexcept {
        CRUCIBLE_TEST_ASSERT(test, pass_number_ > 20 && short_takes_ > 100 && moves_ > 100 && refusals_ > 100);
    }

private:
    void drain() noexcept {
        space_.drain();
        pushed_ = 0;
    }
    // Ends each block, and takes one block up to the last granules of the space, which is the first live one.  So the next
    // blocks with this sum of granules stand beside each other, and the last one ends at the end of the space.
    void take_all_but(TestRunnerCtx const& test, std::uint32_t granules) noexcept {
        end_each_block(test);
        // The counts of these blocks replace each note, and no later block stands at the place of an earlier one.  The space
        // has more granules than each layout after them.
        for (std::uint32_t note = 0; note < alloc::kKeptNotes; ++note) {
            static_cast<void>(take_block(test, 2500 + note, Take::whole));
            end_each_block(test);
        }
        static_cast<void>(take_block(test, space_.top() - kUnit - granules, Take::whole));
    }

    // The most blocks of the drawn takes.  The layout of the holes adds some more.
    static constexpr std::size_t kMostDrawn = kMostLive - 8;

    Table const table_{};
    LargeSpace space_{};
    core::Box<Model> model_ = core::mint_box<Model>(::foundation::effects::testing::test().alloc);
    LiveBlocks live_{};
    std::uint32_t name_ = 0;
    // The number of the pass that runs.  Pass 1 starts with the space.
    std::uint32_t pass_number_ = 1;
    std::uint32_t pushed_ = 0;
    std::uint32_t short_takes_ = 0;
    std::uint32_t moves_ = 0;
    std::uint32_t refusals_ = 0;
};

void space_agrees_with_the_model(TestRunnerCtx const& test, std::uint64_t seed) {
    CheckedSpace checked{};
    PhiloxStream draws{seed};
    for (std::uint32_t step = 0; step < 20000; ++step) {
        std::uint32_t const kind = draws.next_word() % 16;
        std::uint32_t const draw = draws.next_word();
        if (step % 256 == 127) {
            checked.take_behind_a_short_hole(test, draws);
        } else if (step % 256 == 255) {
            checked.take_behind_a_stopped_pass(test, draws);
        } else if (kind < 6 && checked.has_room()) {
            static_cast<void>(checked.take_block(
                test, draw_count(draws), draw % 2 == 0 ? CheckedSpace::Take::short_first : CheckedSpace::Take::whole));
        } else if (kind < 12 && checked.has_block()) {
            checked.give_block(test, draw,
                               kind < 8    ? CheckedSpace::Give::whole
                               : kind < 10 ? CheckedSpace::Give::with_the_turn
                                           : CheckedSpace::Give::onto_the_stack);
        } else if (kind == 12) {
            checked.move_frames(test, kUnit << draw % 2,
                                draw / 4 % 4 == 0 ? CheckedSpace::Move::refused : CheckedSpace::Move::done);
        } else if (kind == 13) {
            checked.refuse_place(draw_count(draws));
        } else {
            checked.step_pass(test, 1 + draw % 1024);
        }
        checked.check(test);
    }
    checked.check_counts(test);
    checked.end_each_block(test);
    checked.check(test);
    pass(test, "  space_agrees_with_the_model: PASSED\n");
}

void space_ends(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    // The largest block has 1 GiB.
    constexpr std::uint32_t kMost = 16384;
    std::uint32_t end = kUnit;
    for (; end + kMost < alloc::kSpaceGranules; end = space.top()) {
        // A block leaves at most one unit free for its start.
        std::uint32_t const first = space.take_top(space.find_top(kMost)).first();
        CRUCIBLE_TEST_ASSERT(test, first == end || first == end + kUnit);
    }
    // The first granules hold no block, and the last block ends where the space ends.
    std::uint32_t const rest = alloc::kSpaceGranules - end;
    CRUCIBLE_TEST_ASSERT(test, rest != 0 && rest < kMost && space.find_top(rest + 1).is_empty());
    CRUCIBLE_TEST_ASSERT(test, space.take_top(space.find_top(rest)).first() == end);
    CRUCIBLE_TEST_ASSERT(test, space.top() == alloc::kSpaceGranules);
    CRUCIBLE_TEST_ASSERT(test, space.find_top(kUnit).is_empty() && space.take(kUnit + 1).is_empty());
    pass(test, "  space_ends: PASSED\n");
}

// The granules of 32 MiB and of 256 MiB.
constexpr std::uint32_t kShortPeriod = 512;
constexpr std::uint32_t kLongPeriod = 4096;

// Takes some blocks of the count, and no two starts are equal modulo the period.
template <std::uint32_t Blocks>
[[nodiscard]] core::FixedArray<GranuleRun, Blocks> take_apart(TestRunnerCtx const& test, LargeSpace& space,
                                                              std::uint32_t count, std::uint32_t period) noexcept {
    core::FixedArray<GranuleRun, Blocks> blocks{};
    for (core::Index<Blocks> const at : core::IndexRange<Blocks>{}) {
        blocks.set(at, take_granules(space, count));
        for (core::Index<Blocks> const before : core::IndexRange<Blocks>{}) {
            if (before == at) break;
            CRUCIBLE_TEST_ASSERT(test, (blocks.at(at).first - blocks.at(before).first) % period != 0);
        }
    }
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole);
    return blocks;
}

// The first cache of AMD gives two lines one tag when their addresses are equal modulo 256 MiB.  So long blocks that live
// together start at different places of that period, also in the hole of earlier blocks.  Past the last block, their places
// of 32 MiB are different too.  The granules between them have no frame, and no block needs more granules in a hole than
// before.
void long_blocks_start_at_different_places(TestRunnerCtx const& test) {
    constexpr std::uint32_t kBlocks = 12;
    for (std::uint32_t const count : core::FixedArray<std::uint32_t, 5>{512, 1024, 2048, 4096, 8192}) {
        Table const table{};
        LargeSpace space{};
        space.start(units(0, 1), table.place());
        core::FixedArray<GranuleRun, kBlocks> const first = take_apart<kBlocks>(test, space, count, kShortPeriod);
        std::uint32_t const top = space.top();
        CRUCIBLE_TEST_ASSERT(test, top - units(0, 1).end() < kBlocks * count + kBlocks * kUnit);
        CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == kBlocks * count);
        for (GranuleRun const block : first)
            space.give(block);
        // The notes give the last places again, and then the blocks of half the count share the hole.
        CRUCIBLE_TEST_ASSERT(test, space.census().holes == 1);
        core::FixedArray<GranuleRun, 8> const again = take_apart<8>(test, space, count, kShortPeriod);
        for (GranuleRun const block : again)
            space.give(block);
        static_cast<void>(take_apart<kBlocks>(test, space, core::max(count / 2, 512U), kLongPeriod));
        CRUCIBLE_TEST_ASSERT(test, space.top() == top);
    }
    constexpr std::uint32_t kCount = 4096;
    {
        // A hole that is as long as three blocks serves three blocks.
        Table const table{};
        LargeSpace space{};
        space.start(units(0, 1), table.place());
        GranuleRun const long_one = take_granules(space, 3 * kCount);
        std::uint32_t const top = space.top();
        space.give(long_one);
        for (std::uint32_t at = 0; at < 3; ++at)
            CRUCIBLE_TEST_ASSERT(test, take_granules(space, kCount).first == long_one.first + at * kCount);
        CRUCIBLE_TEST_ASSERT(test, space.top() == top && space.census().is_whole);
    }
    {
        // A block that is longer than the last hole starts in that hole, and the free unit before it stays a hole.
        Table const table{};
        LargeSpace space{};
        space.start(units(0, 1), table.place());
        GranuleRun const low = take_granules(space, kCount);
        GranuleRun const high = take_granules(space, kCount);
        CRUCIBLE_TEST_ASSERT(test, high.first == low.end() + kUnit);
        space.give(high);
        GranuleRun const longer = take_granules(space, kCount + 100);
        CRUCIBLE_TEST_ASSERT(test, longer.first == high.first && space.top() == longer.end());
        LargeSpace::Census const facts = space.census();
        CRUCIBLE_TEST_ASSERT(test, facts.is_whole && facts.holes == 1 && facts.free_granules == kUnit);
        CRUCIBLE_TEST_ASSERT(test, facts.framed_granules == low.count + longer.count);
        space.give(longer);
        CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) + run_pass(space) == longer.count / kUnit);
        CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == low.count);
    }
    pass(test, "  long_blocks_start_at_different_places: PASSED\n");
}

// The place for moved pages has the offset of their run in 2 MiB, for each offset and each top.  The granules before it are a
// free hole with no frame.
void place_for_moved_pages_keeps_their_offset(TestRunnerCtx const& test) {
    constexpr std::uint32_t kCount = 3 * kUnit + 5;
    for (std::uint32_t odd = 0; odd < kUnit; ++odd) {
        Table const table{};
        LargeSpace space{};
        space.start(units(0, 1), table.place());
        GranuleRun const block = take_granules(space, kUnit + odd);
        for (std::uint32_t offset = 0; offset < kUnit; ++offset) {
            std::uint32_t const top = space.top();
            std::uint32_t const framed = space.census().framed_granules;
            alloc::TopPlace const found = space.find_end(GranuleRun{5 * kUnit + offset, kCount});
            CRUCIBLE_TEST_ASSERT(test, found.first() % kUnit == offset && found.end() == found.first() + kCount);
            CRUCIBLE_TEST_ASSERT(test, found.first() >= top && found.first() < top + kUnit);
            alloc::FreePlace place = space.take_top(found);
            CRUCIBLE_TEST_ASSERT(test, place.first() == found.first() && space.top() == found.end());
            alloc::NoOldRuns old{};
            alloc::NewBlock const moved = space.note_frames(static_cast<alloc::FreePlace&&>(place), old);
            CRUCIBLE_TEST_ASSERT(test, moved.fresh == kCount && moved.run == GranuleRun{found.first(), kCount});
            LargeSpace::Census const facts = space.census();
            CRUCIBLE_TEST_ASSERT(test, facts.is_whole && facts.blocks == offset + 2);
            CRUCIBLE_TEST_ASSERT(test, facts.framed_granules == framed + kCount);
        }
        // The space ends before a place whose offset needs more granules than are left.
        std::uint32_t const left = alloc::kSpaceGranules - space.top();
        CRUCIBLE_TEST_ASSERT(test, !space.find_end(GranuleRun{space.top() % kUnit, left}).is_empty());
        CRUCIBLE_TEST_ASSERT(test, space.find_end(GranuleRun{space.top() % kUnit, left + 1}).is_empty());
        CRUCIBLE_TEST_ASSERT(test, space.find_end(GranuleRun{space.top() % kUnit + 1, left}).is_empty());
        space.give(block);
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole);
    }
    pass(test, "  place_for_moved_pages_keeps_their_offset: PASSED\n");
}

void turn_has_one_holder(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    CRUCIBLE_TEST_ASSERT(test, space.try_take_turn(kOwnMark) && !space.try_take_turn(kOwnMark));
    CRUCIBLE_TEST_ASSERT(test, !space.has_free_turn() && !space.has_lost_turn(kOwnMark));
    CRUCIBLE_TEST_ASSERT(test, space.has_lost_turn(kChildMark));
    space.end_turn();
    CRUCIBLE_TEST_ASSERT(test, space.has_free_turn() && !space.has_lost_turn(kChildMark));
    pass(test, "  turn_has_one_holder: PASSED\n");
}

void old_runs_are_the_ones_with_a_frame(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(units(0, 1), table.place());
    // Forty blocks of three units with one unit between two of them, whose frames go away.
    constexpr std::uint32_t kBlocks = 40;
    for (std::uint32_t block = 0; block < kBlocks; ++block)
        CRUCIBLE_TEST_ASSERT(test, take(space, 3).end() == take(space, 1).first);
    for (std::uint32_t block = 0; block < kBlocks; ++block)
        space.give(units(1 + 4 * block + 3, 1));
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && run_pass(space) == kBlocks);
    for (std::uint32_t block = 0; block < kBlocks; ++block)
        space.give(units(1 + 4 * block, 3));
    alloc::OldRuns old{};
    alloc::NewBlock const first = space.note_frames(space.take(4 * kBlocks * kUnit), old);
    GranuleRun const whole = first.run;
    CRUCIBLE_TEST_ASSERT(test, whole == units(1, 4 * kBlocks) && first.fresh == kBlocks * kUnit);
    std::uint32_t runs = 0;
    std::uint32_t granules = 0;
    std::uint32_t end = 0;
    old.each([&](GranuleRun run) noexcept {
        CRUCIBLE_TEST_ASSERT(test, run.first >= end && (run.first - whole.first) % (4 * kUnit) == 0);
        end = run.end();
        granules += run.count;
        ++runs;
    });
    // Fifteen runs stand alone, and the last one covers the other blocks with the granules between them.
    CRUCIBLE_TEST_ASSERT(test, runs == 16 && end == whole.end() - kUnit);
    CRUCIBLE_TEST_ASSERT(test, granules == (15 * 3 + 4 * (kBlocks - 15) - 1) * kUnit);
    space.give(whole);
    alloc::OldRuns all{};
    CRUCIBLE_TEST_ASSERT(test, space.note_frames(space.take(4 * kBlocks * kUnit), all).fresh == 0);
    all.each([&](GranuleRun run) noexcept { CRUCIBLE_TEST_ASSERT(test, run == whole); });
    pass(test, "  old_runs_are_the_ones_with_a_frame: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    block_comes_back_at_its_place(test);
    note_finds_its_place_behind_other_records(test);
    each_note_serves_one_block(test);
    last_hole_serves_behind_a_short_one(test);
    last_hole_serves_behind_one_in_a_call(test);
    granule_waits_two_passes(test);
    pass_ends_behind_a_longer_last_block(test);
    first_pass_sees_later_blocks(test);
    pass_goes_on_in_a_joined_hole(test);
    warm_hole_needs_no_bits(test);
    unused_place_gets_no_note(test);
    granule_of_a_call_goes_to_no_block(test);
    short_take_tells_what_is_left(test);
    frames_of_a_hole_go_away(test);
    chunk_looks_behind_a_shorter_hole(test);
    busy_space_keeps_its_frames(test);
    open_place_needs_no_call(test);
    constexpr std::uint64_t kSeeds = ::crucible::test::kIsUnderThreadSanitizer ? 1 : 4;
    for (std::uint64_t seed = 1; seed <= kSeeds; ++seed)
        space_agrees_with_the_model(test, seed);
    space_ends(test);
    long_blocks_start_at_different_places(test);
    place_for_moved_pages_keeps_their_offset(test);
    turn_has_one_holder(test);
    old_runs_are_the_ones_with_a_frame(test);
    pass(test, "test_alloc_large_space: PASSED\n");
    return 0;
}
