// A space of the large blocks (foundation/alloc/LargeSpace.h) beside a plain model of it.  The space has its table and no
// granules, because no function of it touches a byte of a block.  test_alloc_large_blocks.cpp holds the cases of the process.
//
//   - A block comes back at its last place while its note lives, also out of the middle of a hole.  After eight more free
//     blocks, the block stands at the start of the hole.  A note whose place has a different block gives no block.
//   - The free blocks beside each other are one hole, and a block that no hole takes stands past the last one.
//   - The end of the space only grows.  A block stands in the last hole when that one is long enough and the lists hide it,
//     behind a shorter hole or behind a hole in a call, and the rest of that hole stays free.
//   - Takes, gives, blocks on the stack of the turn, and steps of the pass in a drawn order.  No granule has two owners.
//     After each step, the runs cover each granule up to the end of the space one time, no live block ends behind that end,
//     and the runs, the lists and the bits agree with each other and with the model.
//   - A granule goes back at the earliest in the pass after the one of its give, and it has no frame after the second pass.
//   - The pass ends also when a step stops at the end of the space and a take then covers that place.
//   - A place that a take found and that no block used goes back with no note, so the next take asks for its frames.
//   - A granule of a call goes to no block.  A refused call keeps the frames, and the next pass asks again.
//   - A space of 1 TiB ends: the last block fits, and the next one gets no place.
//   - The turn has one holder, and the turn of a parent process is lost for its child.
//   - The old runs of a block are the ones with a frame, and more of them than the list holds become one run.

#include <foundation/alloc/LargeSpace.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include "philox_stream.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::crucible::test::PhiloxStream;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using alloc::GranuleRun;
using alloc::LargeSpace;
using alloc::PassEnd;

// The marks of a process and of the child of its fork.
constexpr alloc::TurnMark kOwnMark = alloc::mark_of_process(0);
constexpr alloc::TurnMark kChildMark = alloc::mark_of_process(1);

// The table of one space: the bits, and the records behind them.
class Table final {
public:
    [[nodiscard]] alloc::SpaceTable place() const noexcept {
        return alloc::SpaceTable{.middle = memory_.address_of(memory_.whole()) + kBitBytes};
    }

private:
    static constexpr std::uint64_t kRecordBytes = std::uint64_t{alloc::kSpaceGranules} * sizeof(alloc::GranuleRecord);
    static constexpr std::uint64_t kBitBytes =
        alloc::kSpaceGranules / alloc::kGranulesOfWord * sizeof(alloc::GranuleBits);

    os::Reservation memory_ =
        os::reserve_read_write(core::ByteCount{kBitBytes + kRecordBytes}, os::ReserveAlignment::huge_page)
            .expect("the host maps the table of a space");
};

// The place of a block as the large blocks of the process pick it, with the frames of its granules.
[[nodiscard]] GranuleRun take(LargeSpace& space, std::uint32_t count) noexcept {
    alloc::FreePlace place = space.take(count);
    if (place.is_empty()) {
        alloc::TopPlace const top = space.find_top(count);
        if (top.is_empty()) return GranuleRun{};
        place = space.take_top(top);
    }
    alloc::NoOldRuns old{};
    return space.note_frames(std::move(place), old).run;
}

// The give of a block as LargeBlocks does it.  It gives false for a run that is no live block, and changes nothing then.
[[nodiscard]] bool give_checked(LargeSpace& space, GranuleRun run) noexcept {
    if (!space.holds_block(run)) return false;
    space.give_whole(run, kOwnMark);
    return true;
}

// Runs the pass to its end and gives back the granules of each call.
[[nodiscard]] std::uint32_t run_pass(LargeSpace& space) noexcept {
    std::uint32_t returned = 0;
    space.start_pass();
    for (PassEnd end = PassEnd::goes_on; end == PassEnd::goes_on;) {
        end = space.step_pass(512);
        for (GranuleRun const& run : space.runs_in_call())
            returned += run.count;
        space.end_call([](std::size_t) noexcept { return false; });
    }
    return returned;
}

void block_comes_back_at_its_place(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const low = take(space, 10);
    GranuleRun const middle = take(space, 5);
    GranuleRun const wall = take(space, 3);
    CRUCIBLE_TEST_ASSERT(test, low == (GranuleRun{1, 10}) && middle == (GranuleRun{11, 5}) && wall.first == 16);
    space.give(low);
    space.give(middle);
    CRUCIBLE_TEST_ASSERT(test, space.census().holes == 1 && space.census().free_granules == 15);
    // The note finds the last place, and with no note the block stands at the start of the hole.
    CRUCIBLE_TEST_ASSERT(test, take(space, 5) == middle);
    CRUCIBLE_TEST_ASSERT(test, take(space, 4) == (GranuleRun{1, 4}));
    // The note of the ten granules is there, but four of them have an owner now.
    CRUCIBLE_TEST_ASSERT(test, take(space, 10) == (GranuleRun{19, 10}));
    space.give(GranuleRun{1, 4});
    space.give(middle);
    // The notes of eight more free blocks replace the one of the middle block.
    for (std::uint32_t note = 0; note < alloc::kKeptNotes; ++note) {
        GranuleRun const other = take(space, 20 + note);
        // No hole holds the block behind it, so it keeps the free blocks apart.
        CRUCIBLE_TEST_ASSERT(test, take(space, 100).first == other.end());
        space.give(other);
    }
    CRUCIBLE_TEST_ASSERT(test, take(space, 5) == (GranuleRun{1, 5}));
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole);
    pass(test, "  block_comes_back_at_its_place: PASSED\n");
}

// The hole at the end is in the list of its count behind a shorter one, so the lists do not show it.
void last_hole_serves_behind_a_short_one(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const short_one = take(space, 64);
    GranuleRun const wall = take(space, 5);
    GranuleRun const low = take(space, 67);
    GranuleRun const small = take(space, 4);
    std::uint32_t const top = space.top();
    CRUCIBLE_TEST_ASSERT(test, wall.end() == low.first && low.end() == small.first && small.end() == top);
    space.give(low);
    space.give(small);
    space.give(short_one);
    // The hole of 71 granules serves the block, and its last granules stay free.
    CRUCIBLE_TEST_ASSERT(test, take(space, 66) == (GranuleRun{low.first, 66}) && space.top() == top);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().free_granules == 64 + 5);
    CRUCIBLE_TEST_ASSERT(test, take(space, 4) == small);
    CRUCIBLE_TEST_ASSERT(test, take(space, 90) == (GranuleRun{top, 90}) && space.top() == top + 90);
    CRUCIBLE_TEST_ASSERT(test, space.is_block(small) && space.census().is_whole && space.census().blocks == 4);
    pass(test, "  last_hole_serves_behind_a_short_one: PASSED\n");
}

void last_hole_serves_behind_one_in_a_call(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const called = take(space, 100);
    GranuleRun const wall = take(space, 2);
    GranuleRun const last = take(space, 100);
    std::uint32_t const top = space.top();
    space.give(last);
    space.give(called);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(40) == PassEnd::goes_on);
    CRUCIBLE_TEST_ASSERT(test, *space.runs_in_call().begin() == (GranuleRun{called.first, 40}));
    CRUCIBLE_TEST_ASSERT(test, take(space, 99) == (GranuleRun{wall.end(), 99}) && space.top() == top);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().free_granules == 101);
    pass(test, "  last_hole_serves_behind_one_in_a_call: PASSED\n");
}

void granule_waits_two_passes(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const idle = take(space, 300);
    GranuleRun const busy = take(space, 200);
    GranuleRun const wall = take(space, 1);
    static_cast<void>(wall);
    space.give(idle);
    space.give(busy);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    // The take of the period keeps the frames of the busy block.
    CRUCIBLE_TEST_ASSERT(test, take(space, 200) == busy);
    space.give(busy);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 300 && space.census().framed_granules == 201);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 200 && space.census().framed_granules == 1);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && space.census().is_whole);
    pass(test, "  granule_waits_two_passes: PASSED\n");
}

// The first step looks at 64 runs, and the last one of them ends at the end of the space.  So the pass stands there, and
// the next block starts in the hole before it.
void pass_ends_behind_a_longer_last_block(TestRunnerCtx const& test) {
    constexpr std::uint32_t kRuns = 64;
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    for (std::uint32_t run = 0; run < kRuns; ++run)
        static_cast<void>(take(space, 3));
    for (std::uint32_t run = 1; run < kRuns; run += 2)
        space.give(GranuleRun{1 + 3 * run, 3});
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(512) == PassEnd::goes_on && space.top() == 1 + 3 * kRuns);
    CRUCIBLE_TEST_ASSERT(test, take(space, 9) == (GranuleRun{1 + 3 * (kRuns - 1), 9}) && space.census().is_whole);
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(512) == PassEnd::through);
    // The other free granules waited for one pass, and the second one takes them.
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 3 * (kRuns / 2 - 1) && space.census().is_whole);
    pass(test, "  pass_ends_behind_a_longer_last_block: PASSED\n");
}

void unused_place_gets_no_note(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const block = take(space, 64);
    GranuleRun const wall = take(space, 65);
    space.give(block);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && run_pass(space) == 64);
    // A thread looks at the place and does not use it, because no granule of it has a frame.
    alloc::FreePlace refused = space.take(64);
    CRUCIBLE_TEST_ASSERT(test, refused == block && space.count_frames(refused) == 0);
    space.put_back(std::move(refused));
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().free_granules == 64);
    // The next take of the count must ask the bits, and each granule gets its frame bit.
    alloc::ShortTake const next = space.take_short(64, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, next.end == alloc::ShortEnd::placed && next.first == block.first);
    alloc::OldRuns old{};
    CRUCIBLE_TEST_ASSERT(test, space.note_frames(LargeSpace::place_of(next, 64), old).fresh == 64);
    space.end_turn();
    std::uint32_t old_granules = 0;
    old.each([&old_granules](GranuleRun run) noexcept { old_granules += run.count; });
    CRUCIBLE_TEST_ASSERT(test, old_granules == 0 && space.census().is_whole);
    CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == wall.count + 64);
    pass(test, "  unused_place_gets_no_note: PASSED\n");
}

void granule_of_a_call_goes_to_no_block(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const block = take(space, 100);
    GranuleRun const wall = take(space, 2);
    space.give(block);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(40) == PassEnd::goes_on);
    CRUCIBLE_TEST_ASSERT(test, space.runs_in_call().size() == 1);
    GranuleRun const called = *space.runs_in_call().begin();
    CRUCIBLE_TEST_ASSERT(test, called == (GranuleRun{1, 40}));
    // The note and the hole name granules of the call, so the block stands past the last one.
    CRUCIBLE_TEST_ASSERT(test, take(space, 100) == (GranuleRun{wall.end(), 100}));
    CRUCIBLE_TEST_ASSERT(test, take(space, 7) == (GranuleRun{wall.end() + 100, 7}));
    // The hole keeps its place in the lists: after the call, the same take gets its start.
    space.end_call([](std::size_t) noexcept { return true; });
    CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == 209);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 100 && space.census().framed_granules == 109);
    CRUCIBLE_TEST_ASSERT(test, take(space, 8) == (GranuleRun{1, 8}) && space.census().is_whole);
    pass(test, "  granule_of_a_call_goes_to_no_block: PASSED\n");
}

void short_take_tells_what_is_left(TestRunnerCtx const& test) {
    using alloc::ShortEnd;
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const block = take(space, 9);
    GranuleRun const wall = take(space, 2);
    // Each end but owned and busy leaves the turn to the caller.
    CRUCIBLE_TEST_ASSERT(test, space.take_short(9, kOwnMark).end == ShortEnd::missed);
    CRUCIBLE_TEST_ASSERT(test, space.take_short(9, kOwnMark).end == ShortEnd::busy);
    // A give in the turn of a different thread puts the block onto the stack.
    CRUCIBLE_TEST_ASSERT(test, give_checked(space, block) && !give_checked(space, block));
    space.end_turn();
    CRUCIBLE_TEST_ASSERT(test, space.take_short(9, kOwnMark).end == ShortEnd::returned);
    space.drain();
    space.end_turn();
    // The place of the block kept its frames, and the turn ends with the take.
    alloc::ShortTake const same = space.take_short(9, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, same.end == ShortEnd::owned && same.first == block.first && space.has_free_turn());
    CRUCIBLE_TEST_ASSERT(test, space.is_block(block));
    // A run with another count, and one past the last block, is no block, and the space stays as it is.
    CRUCIBLE_TEST_ASSERT(test, !give_checked(space, GranuleRun{block.first, 8}));
    CRUCIBLE_TEST_ASSERT(test, !give_checked(space, GranuleRun{wall.end(), 1}));
    CRUCIBLE_TEST_ASSERT(test, give_checked(space, block) && space.has_free_turn());
    // A step of the purge ages the place, so the caller must ask its bits.
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    alloc::ShortTake const aged = space.take_short(9, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, aged.end == ShortEnd::placed && aged.first == block.first && !space.has_free_turn());
    alloc::NoOldRuns old{};
    alloc::NewBlock const taken = space.note_frames(LargeSpace::place_of(aged, 9), old);
    CRUCIBLE_TEST_ASSERT(test, taken.run == block && taken.fresh == 0);
    space.end_turn();
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().blocks == 2);
    // The marks of 5 and of 133 are the same, and the counts decide.
    GranuleRun const small = take(space, 5);
    GranuleRun const large = take(space, 133);
    CRUCIBLE_TEST_ASSERT(test, give_checked(space, small) && give_checked(space, large));
    alloc::ShortTake const older = space.take_short(5, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, older.end == ShortEnd::owned && older.first == small.first);
    CRUCIBLE_TEST_ASSERT(test, space.take_short(133, kOwnMark).first == large.first && space.census().is_whole);
    pass(test, "  short_take_tells_what_is_left: PASSED\n");
}

void kept_block_is_no_hole(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const low = take(space, 4);
    GranuleRun const kept = take(space, 6);
    GranuleRun const high = take(space, 5);
    GranuleRun const wall = take(space, 1);
    space.keep(kept);
    // No give of a kept block is right, and its neighbors do not join it.
    CRUCIBLE_TEST_ASSERT(test, !space.holds_block(kept) && space.block_at(kept.first).is_empty());
    CRUCIBLE_TEST_ASSERT(test, give_checked(space, low) && give_checked(space, high));
    LargeSpace::Census const beside = space.census();
    CRUCIBLE_TEST_ASSERT(test, beside.is_whole && beside.blocks == 1 && beside.kept == 1 && beside.holes == 2);
    // The purge takes the frames of its neighbors alone, and a take of the count finds another place.
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && run_pass(space) == low.count + high.count);
    CRUCIBLE_TEST_ASSERT(test, take(space, kept.count).first == wall.end());
    space.take_kept(kept);
    CRUCIBLE_TEST_ASSERT(test, space.holds_block(kept) && space.census().is_whole);
    // A kept block goes home with no take before it.
    space.keep(kept);
    space.give_whole(kept, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().holes == 1);
    CRUCIBLE_TEST_ASSERT(test, space.census().free_granules == low.count + kept.count + high.count);
    pass(test, "  kept_block_is_no_hole: PASSED\n");
}

void open_place_needs_no_call(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    CRUCIBLE_TEST_ASSERT(test, space.take_open(1).is_empty());
    space.raise_open_end(100);
    // The first growth looks at the pages of the records, and it tells when the next look is due.
    CRUCIBLE_TEST_ASSERT(test, space.take_open(1).is_empty());
    space.note_next_fill(60);
    CRUCIBLE_TEST_ASSERT(test, space.take_open(50) == (GranuleRun{1, 50}));
    CRUCIBLE_TEST_ASSERT(test, space.take_open(9).is_empty() && space.top() == 51);
    CRUCIBLE_TEST_ASSERT(test, space.take_open(8) == (GranuleRun{51, 8}));
    space.note_next_fill(200);
    // The last open granule stays free, because a join reads its record.
    CRUCIBLE_TEST_ASSERT(test, space.take_open(41).is_empty() && space.take_open(40) == (GranuleRun{59, 40}));
    pass(test, "  open_place_needs_no_call: PASSED\n");
}

// The frames for a chunk: the granules leave their hole at a whole count of themselves, and they come back with no frame.
void frames_of_a_hole_go_away(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const block = take(space, 100);
    GranuleRun const wall = take(space, 40);
    CRUCIBLE_TEST_ASSERT(test, space.take_framed(32).is_empty());
    space.give(block);
    for (std::uint32_t const first : core::FixedArray<std::uint32_t, 2>{32, 64}) {
        alloc::FreePlace place = space.take_framed(32);
        CRUCIBLE_TEST_ASSERT(test, place == (GranuleRun{first, 32}) && space.holds_block(GranuleRun{first, 32}));
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().blocks == 2);
        space.give_unframed(std::move(place));
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().holes == 1);
    }
    CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == 140 - 64 && space.take_framed(32).is_empty());
    // The note still names the place, and its take must ask the bits.
    alloc::ShortTake const again = space.take_short(100, kOwnMark);
    CRUCIBLE_TEST_ASSERT(test, again.end == alloc::ShortEnd::placed && again.first == block.first);
    alloc::NoOldRuns old{};
    CRUCIBLE_TEST_ASSERT(test, space.note_frames(LargeSpace::place_of(again, 100), old).fresh == 64);
    space.end_turn();
    // Granules of a call of the purge stay in their hole.
    space.give(block);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0);
    space.start_pass();
    CRUCIBLE_TEST_ASSERT(test, space.step_pass(64) == PassEnd::goes_on && space.runs_in_call().size() == 1);
    CRUCIBLE_TEST_ASSERT(test, space.take_framed(32).is_empty() && space.take_framed(16) == (GranuleRun{80, 16}));
    CRUCIBLE_TEST_ASSERT(test, wall.first == 101);
    pass(test, "  frames_of_a_hole_go_away: PASSED\n");
}

// A space of 200 granules gives frames while more than 100 of them are free.
void busy_space_keeps_its_frames(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
    GranuleRun const low = take(space, 100);
    GranuleRun const middle = take(space, 1);
    GranuleRun const high = take(space, 98);
    CRUCIBLE_TEST_ASSERT(test, space.top() == 200);
    space.give(low);
    CRUCIBLE_TEST_ASSERT(test, space.take_framed(32).is_empty());
    space.give(middle);
    alloc::FreePlace place = space.take_framed(32);
    CRUCIBLE_TEST_ASSERT(test, place == (GranuleRun{32, 32}) && space.take_framed(32).is_empty());
    space.give_unframed(std::move(place));
    space.give(high);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.take_framed(32) == (GranuleRun{64, 32}));
    pass(test, "  busy_space_keeps_its_frames: PASSED\n");
}

constexpr std::uint32_t kModelGranules = 16384;
using ModelIndex = core::Index<kModelGranules>;

// The facts of each granule by hand.
class Model final {
public:
    void take(TestRunnerCtx const& test, GranuleRun run, std::uint32_t name) noexcept {
        for (std::uint32_t at = run.first; at != run.end(); ++at) {
            ModelIndex const granule = index_(at);
            CRUCIBLE_TEST_ASSERT(test, owners_.at(granule) == 0);
            owners_.set(granule, name);
            set_frame_(granule, 1);
        }
    }
    void give(TestRunnerCtx const& test, GranuleRun run, std::uint32_t name, std::uint32_t pass) noexcept {
        for (std::uint32_t at = run.first; at != run.end(); ++at) {
            ModelIndex const granule = index_(at);
            CRUCIBLE_TEST_ASSERT(test, owners_.at(granule) == name);
            owners_.set(granule, 0);
            given_in_.set(granule, pass);
        }
    }
    // The kernel takes the frames of the run in the pass.
    void end_frames(TestRunnerCtx const& test, GranuleRun run, std::uint32_t pass) noexcept {
        for (std::uint32_t at = run.first; at != run.end(); ++at) {
            ModelIndex const granule = index_(at);
            CRUCIBLE_TEST_ASSERT(test, owners_.at(granule) == 0 && has_frame_.at(granule) != 0);
            CRUCIBLE_TEST_ASSERT(test, given_in_.at(granule) < pass);
            set_frame_(granule, 0);
        }
    }
    // A chunk gets the frames of the run.
    void move_frames(TestRunnerCtx const& test, GranuleRun run) noexcept {
        for (std::uint32_t at = run.first; at != run.end(); ++at) {
            ModelIndex const granule = index_(at);
            CRUCIBLE_TEST_ASSERT(test, owners_.at(granule) == 0 && has_frame_.at(granule) != 0);
            set_frame_(granule, 0);
        }
    }
    // The kernel refused to move the frames of the run in the pass.  The granules were a block for that time, so they wait
    // as after a give.
    void refuse_move(TestRunnerCtx const& test, GranuleRun run, std::uint32_t pass) noexcept {
        for (std::uint32_t at = run.first; at != run.end(); ++at) {
            ModelIndex const granule = index_(at);
            CRUCIBLE_TEST_ASSERT(test, owners_.at(granule) == 0 && has_frame_.at(granule) != 0);
            given_in_.set(granule, pass);
        }
    }
    // At the end of a pass, each granule that was free for the whole pass and the one before it has no frame.
    void check_end_of_pass(TestRunnerCtx const& test, std::uint32_t pass) const noexcept {
        for (ModelIndex const granule : core::IndexRange<kModelGranules>{})
            if (owners_.at(granule) == 0 && has_frame_.at(granule) != 0)
                CRUCIBLE_TEST_ASSERT(test, given_in_.at(granule) + 2 > pass);
    }
    [[nodiscard]] std::uint32_t count_frames() const noexcept { return frames_; }

private:
    [[nodiscard]] static ModelIndex index_(std::uint32_t granule) noexcept {
        return ModelIndex::check(granule).expect("the drawn blocks stay in the model");
    }
    void set_frame_(ModelIndex granule, std::uint32_t frame) noexcept {
        frames_ += frame - has_frame_.at(granule);
        has_frame_.set(granule, frame);
    }

    core::FixedArray<std::uint32_t, kModelGranules> owners_{};
    core::FixedArray<std::uint32_t, kModelGranules> has_frame_{};
    // The pass that ran, or that ended last, at the give of the granule.
    core::FixedArray<std::uint32_t, kModelGranules> given_in_{};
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
    if (kind < 2) return 3 + draws.next_word() % 5;
    return kind == 2 ? 1 + draws.next_word() % 90 : 64 + draws.next_word() % 8;
}

// A space beside its model, with the live blocks of the two.
class CheckedSpace final {
public:
    CheckedSpace() noexcept { space_.start(0, table_.place()); }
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
                static_cast<void>(space_.note_frames(LargeSpace::place_of(same, count), old));
            } else {
                drain();
                run = take(space_, count);
            }
            if (same.end != alloc::ShortEnd::busy) space_.end_turn();
        }
        CRUCIBLE_TEST_ASSERT(test, run.count == count && space_.has_free_turn());
        model_.take(test, run, ++name_);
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
        CRUCIBLE_TEST_ASSERT(test, space_.is_block(block.run));
        model_.give(test, block.run, block.name, pass_number_);
        switch (way) {
            case Give::whole:
                CRUCIBLE_TEST_ASSERT(test, give_checked(space_, block.run) && space_.has_free_turn());
                pushed_ = 0;
                return;
            case Give::with_the_turn:
                space_.give(block.run);
                return;
            case Give::onto_the_stack:
                space_.push(block.run);
                CRUCIBLE_TEST_ASSERT(test, !space_.is_block(block.run));
                ++pushed_;
                return;
            default:
                core::unreachable();
        }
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
            model_.refuse_move(test, run, pass_number_);
            space_.put_back(std::move(place));
        } else {
            model_.move_frames(test, run);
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
            model_.end_frames(test, run, pass_number_);
        space_.end_call([](std::size_t) noexcept { return false; });
        if (end != PassEnd::through) return;
        model_.check_end_of_pass(test, pass_number_);
        space_.start_pass();
        ++pass_number_;
    }

    // Two holes of one list with a wall between them, and no other hole.  The longer one ends at the end of the space, and
    // the shorter one is too short for the next block.
    void take_behind_a_short_hole(TestRunnerCtx const& test, PhiloxStream& draws) noexcept {
        std::uint32_t const bits = 2 + draws.next_word() % 3;
        std::uint32_t const width = std::uint32_t{1} << bits;
        std::uint32_t const low = (8 + draws.next_word() % 8) << bits;
        std::uint32_t const less = low + draws.next_word() % (width - 2);
        std::uint32_t const count = less + 1 + draws.next_word() % (low + width - 2 - less);
        std::uint32_t const more = count + 1 + draws.next_word() % (low + width - 1 - count);
        std::uint32_t const between = 1 + draws.next_word() % 7;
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

    // One step of a pass looks at 64 runs, and the last one of them is a hole at the end of the space.  Then the next block
    // takes that hole and the granules behind it, and the pass must go on at its start.
    void take_behind_a_stopped_pass(TestRunnerCtx const& test, PhiloxStream& draws) noexcept {
        constexpr std::uint32_t kRunsOfStep = 64;
        constexpr std::uint32_t kCount = 3;
        take_all_but(test, (kRunsOfStep - 1) * kCount);
        while (live_.size() != kRunsOfStep)
            static_cast<void>(take_block(test, kCount, Take::whole));
        std::uint32_t const top = space_.top();
        for (std::uint32_t const pass = pass_number_; pass_number_ == pass;)
            step_pass(test, kRunsOfStep);
        // The place of a block that leaves the list goes to the last one, so the gives begin with the last odd place.
        for (std::uint32_t run = kRunsOfStep; run != 0; run -= 2)
            give_block(test, run - 1, Give::with_the_turn);
        std::uint32_t const pass = pass_number_;
        step_pass(test, kRunsOfStep);
        CRUCIBLE_TEST_ASSERT(test, pass_number_ == pass);
        GranuleRun const block = take_block(test, kCount + 1 + draws.next_word() % 90, Take::whole);
        CRUCIBLE_TEST_ASSERT(test, block.first == top - kCount && block.end() == space_.top());
        give_block(test, 0, Give::whole);
    }

    // The runs cover each granule up to the end of the space one time, and no live block ends behind it.
    void check(TestRunnerCtx const& test) const noexcept {
        LargeSpace::Census const census = space_.census();
        CRUCIBLE_TEST_ASSERT(test, census.is_whole && census.blocks == live_.size() && census.returned == pushed_);
        CRUCIBLE_TEST_ASSERT(test, live_.last_end() <= space_.top());
        CRUCIBLE_TEST_ASSERT(test, census.framed_granules == model_.count_frames());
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
            static_cast<void>(take_block(test, 600 + note, Take::whole));
            end_each_block(test);
        }
        static_cast<void>(take_block(test, space_.top() - 1 - granules, Take::whole));
    }

    // The most blocks of the drawn takes.  The layout of the holes adds some more.
    static constexpr std::size_t kMostDrawn = kMostLive - 8;

    Table const table_{};
    LargeSpace space_{};
    Model model_{};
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
            checked.move_frames(test, std::uint32_t{8} << draw % 4,
                                draw / 4 % 4 == 0 ? CheckedSpace::Move::refused : CheckedSpace::Move::done);
        } else if (kind == 13) {
            checked.refuse_place(draw_count(draws));
        } else {
            checked.step_pass(test, 1 + draw % 64);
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
    space.start(0, table.place());
    constexpr std::uint32_t kHalf = alloc::kSpaceGranules / 2;
    CRUCIBLE_TEST_ASSERT(test, space.take_top(space.find_top(kHalf)) == (GranuleRun{1, kHalf}));
    // One granule stands before the first block, and one stays free behind the last one.
    CRUCIBLE_TEST_ASSERT(test, space.find_top(kHalf - 1).is_empty());
    alloc::TopPlace const rest = space.find_top(kHalf - 2);
    CRUCIBLE_TEST_ASSERT(test, space.take_top(rest) == (GranuleRun{kHalf + 1, kHalf - 2}));
    CRUCIBLE_TEST_ASSERT(test, space.find_top(1).is_empty() && space.take(1).is_empty());
    pass(test, "  space_ends: PASSED\n");
}

void turn_has_one_holder(TestRunnerCtx const& test) {
    Table const table{};
    LargeSpace space{};
    space.start(0, table.place());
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
    space.start(0, table.place());
    // Forty blocks of three granules with one granule between two of them, whose frame goes away.
    constexpr std::uint32_t kBlocks = 40;
    for (std::uint32_t block = 0; block < kBlocks; ++block)
        CRUCIBLE_TEST_ASSERT(test, take(space, 3).end() == take(space, 1).first);
    for (std::uint32_t block = 0; block < kBlocks; ++block)
        space.give(GranuleRun{1 + 4 * block + 3, 1});
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && run_pass(space) == kBlocks);
    for (std::uint32_t block = 0; block < kBlocks; ++block)
        space.give(GranuleRun{1 + 4 * block, 3});
    alloc::OldRuns old{};
    alloc::NewBlock const first = space.note_frames(space.take(4 * kBlocks), old);
    GranuleRun const whole = first.run;
    CRUCIBLE_TEST_ASSERT(test, whole == (GranuleRun{1, 4 * kBlocks}) && first.fresh == kBlocks);
    std::uint32_t runs = 0;
    std::uint32_t granules = 0;
    std::uint32_t end = 0;
    old.each([&](GranuleRun run) noexcept {
        CRUCIBLE_TEST_ASSERT(test, run.first >= end && (run.first - whole.first) % 4 == 0);
        end = run.end();
        granules += run.count;
        ++runs;
    });
    // Fifteen runs stand alone, and the last one covers the other blocks with the granules between them.
    CRUCIBLE_TEST_ASSERT(test, runs == 16 && end == whole.end() - 1);
    CRUCIBLE_TEST_ASSERT(test, granules == 15 * 3 + 4 * (kBlocks - 15) - 1);
    space.give(whole);
    alloc::OldRuns all{};
    CRUCIBLE_TEST_ASSERT(test, space.note_frames(space.take(4 * kBlocks), all).fresh == 0);
    all.each([&](GranuleRun run) noexcept { CRUCIBLE_TEST_ASSERT(test, run == whole); });
    pass(test, "  old_runs_are_the_ones_with_a_frame: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    block_comes_back_at_its_place(test);
    last_hole_serves_behind_a_short_one(test);
    last_hole_serves_behind_one_in_a_call(test);
    granule_waits_two_passes(test);
    pass_ends_behind_a_longer_last_block(test);
    unused_place_gets_no_note(test);
    granule_of_a_call_goes_to_no_block(test);
    short_take_tells_what_is_left(test);
    kept_block_is_no_hole(test);
    frames_of_a_hole_go_away(test);
    busy_space_keeps_its_frames(test);
    open_place_needs_no_call(test);
    for (std::uint64_t seed = 1; seed <= 4; ++seed)
        space_agrees_with_the_model(test, seed);
    space_ends(test);
    turn_has_one_holder(test);
    old_runs_are_the_ones_with_a_frame(test);
    pass(test, "test_alloc_large_space: PASSED\n");
    return 0;
}
