// The slots of a space of the large blocks (foundation/alloc/LargeSpace.h), for programs that leave their blocks empty.
// The space has its table and no granules.  The test keeps the frames that a real program would have.
//
//   - A block of a one-word program gets a room, and later blocks of each length start at the same granule again.
//   - A take gets the slot whose frames fit the written part best, and a full block gets no slot.
//   - A block with an exact place and old frames gives the ones behind its written part back when it becomes a slot.
//     The record tells of these frames too when another thread turns the habit full in the middle of the give.
//   - After a change to full blocks, a slot gives its frames back with its block, and no exact place starts in it.
//   - Two passes with no block in a slot make a hole of it, and its frames go away.
//   - A small block lives in the slot of a long one.  The second pass takes the frames behind it, and the slot has its whole
//     room again.  The block can die during that call, the kernel can refuse the call, and the size can turn full.
//   - A question about a kept block ends when the purge returns frames before it.
//   - The rooms end one time.  Then each free slot is a part of a hole, and each later block has an exact place.
//     A note of the time before the slot tells of no warm place then.
//   - Granules with no frame that join a long warm hole stay granules with no frame.
//   - A random program with habits that change, moves of the pages of dying slots, refused calls, a pass and the end of the
//     rooms: no two blocks share a granule, the old runs of a block cover each granule with a frame, and the count of the held
//     granules agrees after each step.  With no block left, three passes take each frame.

#include <foundation/alloc/LargeSpace.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Index.h>

#include "../under_thread_sanitizer.h"
#include "large_space_table.h"
#include "philox_stream.h"

#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::crucible::test::PhiloxStream;
using ::crucible::test::SpaceTableMemory;
using ::crucible::test::take_granules;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using alloc::GranuleRun;
using alloc::LargeSpace;

constexpr alloc::TurnMark kOwnMark = alloc::mark_of_process(0);
constexpr std::uint32_t kFirst = alloc::kFewestGranules;
// The least room of a slot.
constexpr std::uint32_t kRoom = 2048;
// The free granules between two rooms, whose starts would be equal modulo 32 MiB with none.
constexpr std::uint32_t kLead = alloc::kFewestGranules;

// The granules of a block that a program with this emptiness writes.
[[nodiscard]] constexpr std::uint32_t written_of(std::uint32_t emptiness, std::uint32_t count) noexcept {
    if (emptiness == 0) return count;
    if (emptiness == 1) return count - count / 4;
    return emptiness == alloc::kEmptiest ? 1 : count >> (emptiness - 1);
}

// Tells the space about one block of the count that a program with the emptiness wrote.
void answer(LargeSpace& space, std::uint32_t count, std::uint32_t emptiness) noexcept {
    std::uint32_t const written = written_of(emptiness, count);
    space.note_answer(count, space.habit(count).ask([count, written](std::uint32_t place) noexcept {
        return alloc::granule_of_place(place, count) < written;
    }));
}
void teach(TestRunnerCtx const& test, LargeSpace& space, std::uint32_t count, std::uint32_t emptiness) noexcept {
    while (!space.habit(count).is_known())
        answer(space, count, emptiness);
    CRUCIBLE_TEST_ASSERT(test, space.habit(count).emptiness() == emptiness);
}

// A space with no block.
class SlotSpace final {
public:
    SlotSpace() noexcept { space.start(GranuleRun{0, kFirst}, table_.place()); }
    SlotSpace(SlotSpace const&) = delete("the space holds the address of the table");
    SlotSpace& operator=(SlotSpace const&) = delete("the space holds the address of the table");

private:
    SpaceTableMemory table_{};

public:
    LargeSpace space{};
};

// Runs the pass to its end and gives back the granules of each call.
[[nodiscard]] std::uint32_t run_pass(LargeSpace& space) noexcept {
    std::uint32_t returned = 0;
    space.start_pass();
    for (alloc::PassEnd end = alloc::PassEnd::goes_on; end == alloc::PassEnd::goes_on;) {
        end = space.step_pass(512);
        for (GranuleRun const& run : space.runs_in_call())
            returned += run.count;
        space.end_call([](std::size_t) noexcept { return false; });
    }
    return returned;
}

void slot_keeps_its_start(TestRunnerCtx const& test) {
    SlotSpace held{};
    LargeSpace& space = held.space;
    teach(test, space, 64, alloc::kEmptiest);
    teach(test, space, 300, alloc::kEmptiest);
    GranuleRun const first = take_granules(space, 64);
    GranuleRun const second = take_granules(space, 256);
    CRUCIBLE_TEST_ASSERT(test, first.first == kFirst && second.first == kFirst + kRoom + kLead);
    std::uint32_t const top = space.top();
    CRUCIBLE_TEST_ASSERT(test, top == kFirst + 2 * kRoom + kLead);
    space.give(first);
    space.give(second);
    CRUCIBLE_TEST_ASSERT(test, space.census().slots == 2 && space.census().free_granules == kLead);
    // Each length fits into each room, so the starts stay and the end of the space stays too.
    for (std::uint32_t count = 256; count < 512; count += 5) {
        GranuleRun const one = take_granules(space, count);
        GranuleRun const other = take_granules(space, 64);
        CRUCIBLE_TEST_ASSERT(test, one.count == count && one.first != other.first);
        CRUCIBLE_TEST_ASSERT(test, core::min(one.first, other.first) == first.first);
        CRUCIBLE_TEST_ASSERT(test, core::max(one.first, other.first) == second.first);
        CRUCIBLE_TEST_ASSERT(test, space.top() == top && space.census().is_whole);
        CRUCIBLE_TEST_ASSERT(test, space.try_give(one, kOwnMark) && !space.try_give(one, kOwnMark));
        CRUCIBLE_TEST_ASSERT(test, space.try_give(other, kOwnMark));
    }
    // A block that is longer than the room raises the room of the next slot.
    teach(test, space, 3000, alloc::kEmptiest);
    GranuleRun const longer = take_granules(space, 3000);
    CRUCIBLE_TEST_ASSERT(test, longer.first == top + kLead && space.top() == top + kLead + 4096);
    pass(test, "  slot_keeps_its_start: PASSED\n");
}

void take_gets_the_slot_that_fits(TestRunnerCtx const& test) {
    SlotSpace held{};
    LargeSpace& space = held.space;
    constexpr std::uint32_t kHalf = 2;
    teach(test, space, 100, kHalf);
    teach(test, space, 400, kHalf);
    teach(test, space, 1600, kHalf);
    teach(test, space, 40, 0);
    GranuleRun const low = take_granules(space, 100);
    GranuleRun const middle = take_granules(space, 400);
    GranuleRun const high = take_granules(space, 1600);
    // The slot that came back last is at the front of its list, and the written part decides before that.
    space.give(middle);
    space.give(high);
    space.give(low);
    CRUCIBLE_TEST_ASSERT(test, take_granules(space, 400).first == middle.first);
    CRUCIBLE_TEST_ASSERT(test, take_granules(space, 1600).first == high.first);
    // No slot has the frames of this part, so the block gets the one with the most.
    CRUCIBLE_TEST_ASSERT(test, take_granules(space, 390).first == low.first);
    CRUCIBLE_TEST_ASSERT(test, space.census().slots == 0 && space.census().is_whole);
    // A full block starts at the end of the space, and the next one stands beside it.
    std::uint32_t const top = space.top();
    CRUCIBLE_TEST_ASSERT(test,
                         take_granules(space, 40) == GranuleRun(top, 40) && take_granules(space, 41).first == top + 40);
    pass(test, "  take_gets_the_slot_that_fits: PASSED\n");
}

// A thread of another node uses a place only when it has most of the frames that the program writes.  The written part of a
// slot can be longer than the block.
void long_slot_has_each_frame_of_a_short_block(TestRunnerCtx const& test) {
    constexpr std::uint32_t kLong = 200;
    constexpr std::uint32_t kShort = 100;
    SlotSpace held{};
    LargeSpace& space = held.space;
    teach(test, space, kLong, 1);
    teach(test, space, kShort, 1);
    GranuleRun const block = take_granules(space, kLong);
    space.give(block);
    alloc::FreePlace place = space.take(kShort);
    CRUCIBLE_TEST_ASSERT(test, place.first() == block.first && space.has_most_frames(place));
    space.put_back(static_cast<alloc::FreePlace&&>(place));
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().framed_granules == kLong);
    pass(test, "  long_slot_has_each_frame_of_a_short_block: PASSED\n");
}

void old_frames_of_an_exact_place_go_away(TestRunnerCtx const& test) {
    SlotSpace held{};
    LargeSpace& space = held.space;
    constexpr std::uint32_t kCount = 200;
    constexpr std::uint32_t kHalf = 2;
    GranuleRun const before = take_granules(space, kCount);
    GranuleRun const wall = take_granules(space, 40);
    space.give(before);
    GranuleRun const old = take_granules(space, kCount);
    GranuleRun const fresh = take_granules(space, kCount);
    CRUCIBLE_TEST_ASSERT(test, old == before && wall.first == before.end());
    // An unknown habit asks about each block, and a known one of half blocks only about the block with frames of its own.
    CRUCIBLE_TEST_ASSERT(test, space.tells_its_own_frames(old) && space.tells_its_own_frames(fresh));
    CRUCIBLE_TEST_ASSERT(test, space.frames_to_drop(old).is_empty() && space.frames_to_drop(fresh).is_empty());
    teach(test, space, kCount, kHalf);
    CRUCIBLE_TEST_ASSERT(test, !space.tells_its_own_frames(old) && space.tells_its_own_frames(fresh));
    CRUCIBLE_TEST_ASSERT(test, space.frames_to_drop(fresh).is_empty());
    GranuleRun const due = space.frames_to_drop(old);
    CRUCIBLE_TEST_ASSERT(test, due == GranuleRun(old.first + kCount / 2, kCount / 2));
    std::uint32_t const framed = space.census().framed_granules;
    space.start_slot(old, due);
    space.start_slot(fresh, GranuleRun{});
    space.give(old);
    space.give(fresh);
    CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == framed - kCount / 2 && space.census().is_whole);
    CRUCIBLE_TEST_ASSERT(test, space.census().slots == 2 && space.census().holes == 0);
    // The slot of the old place holds a block of this count again, and its questions are right from here on.
    GranuleRun const again = take_granules(space, kCount);
    GranuleRun const other = take_granules(space, kCount);
    CRUCIBLE_TEST_ASSERT(test, core::min(again.first, other.first) == old.first);
    CRUCIBLE_TEST_ASSERT(test, space.tells_its_own_frames(again) && space.tells_its_own_frames(other));
    pass(test, "  old_frames_of_an_exact_place_go_away: PASSED\n");
}

// A thread gives the frames behind the written part of its block back, and then another thread turns the habit full.
void habit_changes_after_the_drop(TestRunnerCtx const& test) {
    constexpr std::uint32_t kCount = 200;
    constexpr std::uint32_t kHalf = 2;
    SlotSpace held{};
    LargeSpace& space = held.space;
    GranuleRun const before = take_granules(space, kCount);
    static_cast<void>(take_granules(space, 40));
    space.give(before);
    GranuleRun const old = take_granules(space, kCount);
    teach(test, space, kCount, kHalf);
    GranuleRun const due = space.frames_to_drop(old);
    CRUCIBLE_TEST_ASSERT(test, old == before && due.count == kCount / 2);
    while (!space.habit(kCount).fills_blocks())
        answer(space, kCount, 0);
    space.start_slot(old, due);
    space.give(old);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().framed_granules == kCount / 2 + 40);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) + run_pass(space) == kCount / 2);
    pass(test, "  habit_changes_after_the_drop: PASSED\n");
}

void change_to_full_blocks_empties_the_slots(TestRunnerCtx const& test) {
    SlotSpace held{};
    LargeSpace& space = held.space;
    constexpr std::uint32_t kCount = 256;
    teach(test, space, kCount, alloc::kEmptiest);
    // Only a settled habit can turn full.  Before that, a fuller block is a correction.
    while (!space.habit(kCount).is_settled())
        answer(space, kCount, alloc::kEmptiest);
    GranuleRun const first = take_granules(space, kCount);
    GranuleRun const second = take_granules(space, kCount);
    CRUCIBLE_TEST_ASSERT(test, space.frames_to_drop(first).is_empty());
    answer(space, kCount, 0);
    CRUCIBLE_TEST_ASSERT(test, space.habit(kCount).has_turned_full());
    CRUCIBLE_TEST_ASSERT(test, space.frames_to_drop(first) == first && space.census().framed_granules == 2 * kCount);
    CRUCIBLE_TEST_ASSERT(test, space.count_give(space.find_live(first)));
    space.start_slot(first, first);
    space.give(first);
    alloc::LargeSpace::Census const one = space.census();
    CRUCIBLE_TEST_ASSERT(test, one.is_whole && one.slots == 1 && one.framed_granules == kCount);
    CRUCIBLE_TEST_ASSERT(test, one.holes == 1 && one.free_granules == kLead);
    // A refused call keeps the frames, so the granules of this block become a hole, and the rest of the room stays a slot.
    space.start_slot(second, GranuleRun{second.first, 0});
    space.give(second);
    alloc::LargeSpace::Census const both = space.census();
    CRUCIBLE_TEST_ASSERT(test, both.is_whole && both.slots == 2 && both.holes == 1 && both.framed_granules == kCount);
    std::uint32_t const top = space.top();
    // The free granules before the second room belong to the hole too.
    CRUCIBLE_TEST_ASSERT(test, take_granules(space, kCount).first == second.first - kLead);
    GranuleRun const third = take_granules(space, kCount);
    CRUCIBLE_TEST_ASSERT(test, third.first == top && space.frames_to_drop(third).is_empty());
    pass(test, "  change_to_full_blocks_empties_the_slots: PASSED\n");
}

void idle_slot_becomes_a_hole(TestRunnerCtx const& test) {
    SlotSpace held{};
    LargeSpace& space = held.space;
    constexpr std::uint32_t kCount = 256;
    teach(test, space, kCount, alloc::kEmptiest);
    GranuleRun const idle = take_granules(space, kCount);
    GranuleRun const busy = take_granules(space, kCount);
    space.give(idle);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && space.census().slots == 1);
    // A block of the time between two passes makes the slot busy again.
    space.give(take_granules(space, kCount));
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && space.census().slots == 1);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) == kCount);
    alloc::LargeSpace::Census const facts = space.census();
    CRUCIBLE_TEST_ASSERT(test, facts.is_whole && facts.slots == 0 && facts.holes == 1);
    CRUCIBLE_TEST_ASSERT(test, facts.free_granules == kRoom + kLead);
    CRUCIBLE_TEST_ASSERT(test, facts.framed_granules == kCount);
    space.give(busy);
    pass(test, "  idle_slot_becomes_a_hole: PASSED\n");
}

// The ends of a small block that stands in the slot of a long one: it lives on, it dies while a call takes the frames behind
// it, the kernel refuses that call, or its size turns full.
enum class SmallBlockEnd : std::uint8_t {
    lives,
    dies_in_the_call,
    in_a_refused_call,
    turns_full,
    turns_full_beside_a_turn
};

// The frames behind the small block go back at the second pass.  Then the slot has its whole room again, so the next long
// block starts at the same granule.
void frames_behind_a_live_block_go_back(TestRunnerCtx const& test) {
    constexpr std::uint32_t kLong = 4096;
    constexpr std::uint32_t kSmall = 64;
    for (SmallBlockEnd const kind : core::FixedArray<SmallBlockEnd, 5>{
             SmallBlockEnd::lives, SmallBlockEnd::dies_in_the_call, SmallBlockEnd::in_a_refused_call,
             SmallBlockEnd::turns_full, SmallBlockEnd::turns_full_beside_a_turn}) {
        SlotSpace held{};
        LargeSpace& space = held.space;
        auto const framed = [&space, &test] noexcept {
            alloc::LargeSpace::Census const facts = space.census();
            CRUCIBLE_TEST_ASSERT(test, facts.is_whole);
            return facts.framed_granules;
        };
        teach(test, space, kLong, alloc::kEmptiest);
        teach(test, space, kSmall, alloc::kEmptiest);
        GranuleRun const long_one = take_granules(space, kLong);
        space.give(long_one);
        GranuleRun const small = take_granules(space, kSmall);
        CRUCIBLE_TEST_ASSERT(test, small.first == long_one.first && framed() == kLong);
        std::uint32_t const top = space.top();
        bool const turns_full = kind == SmallBlockEnd::turns_full || kind == SmallBlockEnd::turns_full_beside_a_turn;
        CRUCIBLE_TEST_ASSERT(test, !space.leaves_its_slot(small));
        while (turns_full && !space.habit(kSmall).fills_blocks())
            answer(space, kSmall, 0);
        CRUCIBLE_TEST_ASSERT(test, space.leaves_its_slot(small) == turns_full);
        if (kind == SmallBlockEnd::turns_full) {
            // The block takes the frames behind it, so one call has all frames of the slot.  A pass finds none to cut off.
            space.take_frames_behind(small);
            CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) == 0 && space.holds_block(small));
            GranuleRun const due = space.frames_to_drop(small);
            CRUCIBLE_TEST_ASSERT(test, due == long_one);
            space.start_slot(small, due);
            space.give(small);
            CRUCIBLE_TEST_ASSERT(test, framed() == 0 && space.census().slots == 1 && space.census().holes == 0);
            continue;
        }
        if (kind == SmallBlockEnd::turns_full_beside_a_turn) {
            // The owner of the block got no turn, so it knows only its own frames.
            GranuleRun const due = space.frames_to_drop(small);
            CRUCIBLE_TEST_ASSERT(test, due == small);
            space.start_slot(small, due);
            space.give(small);
            // The granules behind the small block are a part of a hole with its bits, so each later exact place can use them.
            CRUCIBLE_TEST_ASSERT(test, framed() == kLong - kSmall && space.census().slots == 0);
            CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) == kLong - kSmall && framed() == 0);
            continue;
        }
        CRUCIBLE_TEST_ASSERT(test, run_pass(space) == 0 && framed() == kLong);
        if (kind == SmallBlockEnd::lives) {
            CRUCIBLE_TEST_ASSERT(test, run_pass(space) == kLong - kSmall && framed() == kSmall);
            CRUCIBLE_TEST_ASSERT(test, space.census().blocks == 1 && space.census().holes == 0);
            space.give(small);
            CRUCIBLE_TEST_ASSERT(test, take_granules(space, kLong) == long_one && space.top() == top);
            continue;
        }
        space.start_pass();
        CRUCIBLE_TEST_ASSERT(test, space.step_pass(512) == alloc::PassEnd::goes_on);
        GranuleRun const in_call = *space.runs_in_call().get(0).expect("the call has the granules behind the block");
        CRUCIBLE_TEST_ASSERT(test, space.runs_in_call().size() == 1 && in_call == (GranuleRun{small.end(), 512}));
        if (kind == SmallBlockEnd::dies_in_the_call) {
            // No take gets a granule of the call.  The slot serves another small block, and a long one opens a new room.
            space.give(small);
            GranuleRun const next = take_granules(space, kSmall);
            GranuleRun const other = take_granules(space, kLong);
            CRUCIBLE_TEST_ASSERT(test, next == small && other.first == top + kLead && !other.overlaps(in_call));
            space.end_call([](std::size_t) noexcept { return false; });
            CRUCIBLE_TEST_ASSERT(test, framed() == kLong + kLong - 512);
            CRUCIBLE_TEST_ASSERT(test, run_pass(space) == kLong - kSmall - 512 && framed() == kLong + kSmall);
            space.give(next);
            CRUCIBLE_TEST_ASSERT(test, take_granules(space, kLong) == long_one);
            continue;
        }
        // The kernel refuses each call of this pass.  A slot tells of no frame behind its longest block, so the granules
        // become a hole with their bits, and a later pass takes their frames.
        for (alloc::PassEnd end = alloc::PassEnd::goes_on; end == alloc::PassEnd::goes_on;) {
            space.end_call([](std::size_t) noexcept { return true; });
            end = space.step_pass(512);
        }
        CRUCIBLE_TEST_ASSERT(test, framed() == kLong && space.census().holes == 1);
        CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) == kLong - kSmall && framed() == kSmall);
        CRUCIBLE_TEST_ASSERT(test, space.holds_block(small) && space.census().blocks == 1);
    }
    pass(test, "  frames_behind_a_live_block_go_back: PASSED\n");
}

// A give keeps its block for the question of the next take.  When the purge returns frames before that, no question is about
// the block, because its pages would look like ones that nobody wrote.
// A full block answers for its own size alone.  The next block of each other size is one to ask about at once, and an empty
// one gets a slot then.
void full_block_answers_for_its_size_alone(TestRunnerCtx const& test) {
    constexpr core::FixedArray<std::uint32_t, 4> kCounts{32, 100, 1000, 16384};
    SlotSpace held{};
    LargeSpace& space = held.space;
    answer(space, 256, 0);
    CRUCIBLE_TEST_ASSERT(test, space.habit(256).fills_blocks() && !space.has_question(256));
    for (std::uint32_t const count : kCounts) {
        CRUCIBLE_TEST_ASSERT(test, space.habit(count).has_no_answer() && space.has_question(count));
        CRUCIBLE_TEST_ASSERT(test, space.is_question_due(count));
        answer(space, count, alloc::kEmptiest);
        CRUCIBLE_TEST_ASSERT(test, !space.habit(count).fills_blocks() && space.habit(256).fills_blocks());
    }
    pass(test, "  full_block_answers_for_its_size_alone: PASSED\n");
}

// A size turns to slots and has none yet.  Its next block takes the noted place of an earlier one with the same count, so it
// takes no new frame, and its give makes the first slot.  A block of another count opens a room.
void first_slot_stands_at_the_noted_place(TestRunnerCtx const& test) {
    constexpr std::uint32_t kCount = 256;
    for (bool const is_short : core::FixedArray<bool, 2>{false, true}) {
        SlotSpace held{};
        LargeSpace& space = held.space;
        GranuleRun const exact = take_granules(space, kCount);
        GranuleRun const wall = take_granules(space, 64);
        space.give(exact);
        teach(test, space, kCount, 2);
        std::uint32_t const top = space.top();
        std::uint32_t const framed = space.census().framed_granules;
        GranuleRun again{};
        if (is_short) {
            alloc::ShortTake const taken = space.take_short(kCount, kOwnMark);
            CRUCIBLE_TEST_ASSERT(test, taken.end == alloc::ShortEnd::placed && taken.first == exact.first);
            alloc::NoOldRuns old{};
            again = space.note_frames(space.place_of(taken), old).run;
            space.end_turn();
        } else {
            again = take_granules(space, kCount);
        }
        CRUCIBLE_TEST_ASSERT(test, again == exact && space.top() == top);
        CRUCIBLE_TEST_ASSERT(test, space.census().framed_granules == framed && space.census().is_whole);
        GranuleRun const due = space.frames_to_drop(again);
        space.start_slot(again, due);
        space.give(again);
        CRUCIBLE_TEST_ASSERT(test, space.census().slots == 1 && space.census().is_whole);
        CRUCIBLE_TEST_ASSERT(test, take_granules(space, kCount) == exact);
        // No block had this count, so it opens a room past the last block.
        GranuleRun const other = take_granules(space, kCount + 1);
        CRUCIBLE_TEST_ASSERT(test, other.first == top && space.top() > top + kCount);
        space.give(wall);
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole);
    }
    // After two passes of the purge, the place has no frame.  Then a room is better, because longer blocks fit there too.
    SlotSpace held{};
    LargeSpace& space = held.space;
    GranuleRun const exact = take_granules(space, kCount);
    GranuleRun const wall = take_granules(space, 64);
    space.give(exact);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) == kCount);
    teach(test, space, kCount, 2);
    std::uint32_t const top = space.top();
    CRUCIBLE_TEST_ASSERT(test, take_granules(space, kCount).first == top && space.top() == top + kRoom);
    space.give(wall);
    CRUCIBLE_TEST_ASSERT(test, space.census().is_whole);
    pass(test, "  first_slot_stands_at_the_noted_place: PASSED\n");
}

void returned_frames_end_the_question(TestRunnerCtx const& test) {
    SlotSpace held{};
    LargeSpace& space = held.space;
    constexpr std::uint32_t kCount = 256;
    auto const give_and_keep = [&test, &space](GranuleRun run) noexcept {
        CRUCIBLE_TEST_ASSERT(test, space.count_give(space.find_live(run)) && space.is_question_due(kCount));
        space.keep_sample(run);
        CRUCIBLE_TEST_ASSERT(test, space.has_question(kCount) && space.try_give(run, kOwnMark));
    };
    GranuleRun const first = take_granules(space, kCount);
    give_and_keep(first);
    CRUCIBLE_TEST_ASSERT(test, space.take_sample() == first && space.take_sample().is_empty());
    GranuleRun const second = take_granules(space, kCount);
    give_and_keep(second);
    CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) == kCount);
    CRUCIBLE_TEST_ASSERT(test, space.take_sample().is_empty() && !space.habit(kCount).is_known());
    // The next give is one to ask about again.
    give_and_keep(take_granules(space, kCount));
    CRUCIBLE_TEST_ASSERT(test, space.take_sample().count == kCount);
    pass(test, "  returned_frames_end_the_question: PASSED\n");
}

void rooms_end_one_time(TestRunnerCtx const& test) {
    SlotSpace held{};
    LargeSpace& space = held.space;
    constexpr std::uint32_t kCount = 256;
    CRUCIBLE_TEST_ASSERT(test, !space.end_rooms());
    teach(test, space, kCount, alloc::kEmptiest);
    GranuleRun const first = take_granules(space, kCount);
    GranuleRun const second = take_granules(space, kCount);
    GranuleRun const live = take_granules(space, kCount);
    space.give(first);
    space.give(second);
    std::uint32_t const framed = space.census().framed_granules;
    CRUCIBLE_TEST_ASSERT(test, space.has_rooms() && space.end_rooms() && !space.has_rooms() && !space.end_rooms());
    alloc::LargeSpace::Census const ended = space.census();
    CRUCIBLE_TEST_ASSERT(test, ended.is_whole && ended.slots == 0 && ended.holes == 1);
    CRUCIBLE_TEST_ASSERT(test, ended.framed_granules == framed && ended.free_granules == 2 * (kRoom + kLead));
    // No later answer brings a room back.
    for (int block = 0; block < 20; ++block)
        answer(space, kCount, alloc::kEmptiest);
    CRUCIBLE_TEST_ASSERT(test, space.habit(kCount).fills_blocks());
    std::uint32_t const top = space.top();
    GranuleRun const longer = take_granules(space, 2 * kRoom);
    CRUCIBLE_TEST_ASSERT(test, longer.first == first.first && space.top() == top);
    space.give(longer);
    // The block of the time before gives its whole room back.
    space.give(live);
    alloc::LargeSpace::Census const last = space.census();
    CRUCIBLE_TEST_ASSERT(test, last.is_whole && last.slots == 0 && last.holes == 1);
    CRUCIBLE_TEST_ASSERT(test, last.free_granules == 3 * kRoom + 2 * kLead);
    pass(test, "  rooms_end_one_time: PASSED\n");
}

// A long block and then a shorter one stood at one place, and the place became a slot, which gave the frames behind its
// written part back.  When the rooms end, the note of the shorter block names a part of a hole, and most of its granules
// have no frame.  The slot is free at that time, or a small block lives in it and comes back later.
void note_of_a_slot_tells_of_no_warm_place(TestRunnerCtx const& test) {
    constexpr std::uint32_t kLong = 256;
    constexpr std::uint32_t kShort = 128;
    constexpr std::uint32_t kPart = 32;
    constexpr std::uint32_t kSmall = 40;
    for (bool const has_small : core::FixedArray<bool, 2>{false, true}) {
        SlotSpace held{};
        LargeSpace& space = held.space;
        GranuleRun const place = take_granules(space, kLong);
        static_cast<void>(take_granules(space, 64));
        space.give(place);
        GranuleRun const noted = take_granules(space, kShort);
        CRUCIBLE_TEST_ASSERT(test, noted.first == place.first);
        space.give(noted);
        teach(test, space, kLong, 4);
        CRUCIBLE_TEST_ASSERT(test, take_granules(space, kLong) == place);
        GranuleRun const due = space.frames_to_drop(place);
        CRUCIBLE_TEST_ASSERT(test, due == (GranuleRun{place.first + kPart, kLong - kPart}));
        space.start_slot(place, due);
        space.give(place);
        GranuleRun const small{place.first, kSmall};
        if (has_small) {
            // The written half of the small block fits the frames of the slot.
            teach(test, space, kSmall, 2);
            CRUCIBLE_TEST_ASSERT(test, take_granules(space, kSmall) == small);
        }
        CRUCIBLE_TEST_ASSERT(test, space.end_rooms());
        if (has_small) space.give(small);
        std::uint32_t const framed = has_small ? kSmall : kPart;
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().framed_granules == framed + 64);
        alloc::ShortTake const taken = space.take_short(kShort, kOwnMark);
        CRUCIBLE_TEST_ASSERT(test, taken.first == place.first && taken.end == alloc::ShortEnd::placed);
        alloc::OldRuns old{};
        alloc::NewBlock const block = space.note_frames(space.place_of(taken), old);
        space.end_turn();
        CRUCIBLE_TEST_ASSERT(test, block.run == noted && block.fresh == kShort - framed);
        space.give(block.run);
        CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) + run_pass(space) == kShort);
    }
    pass(test, "  note_of_a_slot_tells_of_no_warm_place: PASSED\n");
}

// A give with a wrong count finds no block.
// A long hole has a frame in each granule and no bits, and granules with no frame come beside it: the room of a slot whose
// rooms ended, or the granules before a place for moved pages.  The joined hole tells only of the frames of the blocks.
void granules_with_no_frame_stay_so_beside_a_warm_hole(TestRunnerCtx const& test) {
    constexpr std::uint32_t kLong = 1100;
    constexpr std::uint32_t kCount = 256;
    {
        SlotSpace held{};
        LargeSpace& space = held.space;
        teach(test, space, kCount, alloc::kEmptiest);
        GranuleRun const block = take_granules(space, kLong);
        GranuleRun const in_slot = take_granules(space, kCount);
        CRUCIBLE_TEST_ASSERT(test, in_slot.first == block.end());
        space.give(block);
        CRUCIBLE_TEST_ASSERT(test, space.end_rooms());
        space.give(in_slot);
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().framed_granules == kLong + kCount);
        CRUCIBLE_TEST_ASSERT(test, space.census().holes == 1 && space.census().free_granules == kLong + kRoom);
        CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) + run_pass(space) == kLong + kCount);
    }
    {
        SlotSpace held{};
        LargeSpace& space = held.space;
        GranuleRun const block = take_granules(space, kLong);
        space.give(block);
        alloc::TopPlace const found = space.find_end(GranuleRun{space.first(), 64});
        std::uint32_t const lead = found.first() - block.end();
        CRUCIBLE_TEST_ASSERT(test, lead != 0 && lead < alloc::kFewestGranules);
        space.put_back(space.take_top(found));
        CRUCIBLE_TEST_ASSERT(test, space.census().is_whole && space.census().framed_granules == kLong);
        CRUCIBLE_TEST_ASSERT(test, space.census().holes == 1 && space.census().free_granules == kLong + lead + 64);
        CRUCIBLE_TEST_ASSERT(test, run_pass(space) + run_pass(space) + run_pass(space) == kLong);
    }
    pass(test, "  granules_with_no_frame_stay_so_beside_a_warm_hole: PASSED\n");
}

void wrong_count_finds_no_block(TestRunnerCtx const& test) {
    SlotSpace held{};
    LargeSpace& space = held.space;
    teach(test, space, 64, alloc::kEmptiest);
    GranuleRun const block = take_granules(space, 64);
    for (std::uint32_t const count : core::FixedArray<std::uint32_t, 9>{0, 1, 31, 32, 65, 16384, 16385,
                                                                        std::uint32_t{1} << 23, ~std::uint32_t{0}}) {
        GranuleRun const wrong{block.first, count};
        CRUCIBLE_TEST_ASSERT(test, space.find_live(wrong).is_none() && !space.try_give(wrong, kOwnMark));
    }
    CRUCIBLE_TEST_ASSERT(test, space.holds_block(block) && space.try_give(block, kOwnMark) && space.census().is_whole);
    pass(test, "  wrong_count_finds_no_block: PASSED\n");
}

// A program with random blocks.  Each granule that it wrote has a frame, until a call takes it.
class RandomProgram final {
public:
    // The first program leaves the blocks of most octaves empty, because full blocks in exact places keep their habit.
    explicit RandomProgram(std::uint64_t seed) noexcept : draws_{seed} {
        for (core::Index<kOctaves> const octave : core::IndexRange<kOctaves>{})
            emptiness_.set(octave, draws_.next_word() % (alloc::kEmptiest + 2));
        steps_of_habit_ = std::uint32_t{64} << draws_.next_word() % 5;
        for (LengthIndex const at : core::IndexRange<kFewLengths>{})
            lengths_.set(at, draw_length());
        has_few_lengths_ = draws_.next_word() % 2 == 0;
    }

    void step(TestRunnerCtx const& test) noexcept {
        std::uint32_t const kind = draws_.next_word() % 64;
        if (draws_.next_word() % steps_of_habit_ == 0) change_program();
        // Near the end of the model, the program only gives blocks back, and its slots serve later.
        bool const has_room = space().top() + 2 * kRoom <= kGranules;
        if (kind < 28 && live_count_ < kMostLive && has_room) {
            take(test);
        } else if (kind < 58 && live_count_ != 0) {
            give(test, draws_.next_word() % live_count_);
        } else if (kind == 58) {
            refuse_place();
        } else if (kind < 62) {
            step_pass(test, 1 + draws_.next_word() % 512);
        }
        check(test);
    }
    void end_rooms(TestRunnerCtx const& test) noexcept {
        drain();
        if (space().end_rooms()) CRUCIBLE_TEST_ASSERT(test, space().census().slots == 0);
    }
    void end_each_block(TestRunnerCtx const& test) noexcept {
        while (live_count_ != 0) {
            give(test, live_count_ - 1);
            check(test);
        }
        has_refusals_ = false;
        for (std::uint32_t passes = 0; passes < 3;)
            passes += step_pass(test, 512) == alloc::PassEnd::through ? 1U : 0U;
        // A slot with no frame can stay, because it costs only addresses.
        CRUCIBLE_TEST_ASSERT(test, held_ == 0 && space().census().framed_granules == 0);
        for (core::Index<kGranules> const granule : core::IndexRange<kGranules>{})
            CRUCIBLE_TEST_ASSERT(test, has_frame_.at(granule) == 0);
    }
    [[nodiscard]] std::uint32_t slot_takes() const noexcept { return slot_takes_; }
    [[nodiscard]] std::uint32_t drops() const noexcept { return drops_; }
    [[nodiscard]] std::uint32_t moves() const noexcept { return moves_; }

private:
    static constexpr std::uint32_t kGranules = 1U << 18;
    static constexpr std::uint32_t kMostLive = 16;
    static constexpr std::uint32_t kOctaves = 8;
    using Granule = core::Index<kGranules>;
    static constexpr std::uint32_t kFewLengths = 8;
    using LiveIndex = core::Index<kMostLive>;
    using LengthIndex = core::Index<kFewLengths>;

    [[nodiscard]] std::uint32_t draw_length() noexcept {
        std::uint32_t const power = alloc::kFewestGranules << draws_.next_word() % 6;
        return power + draws_.next_word() % power;
    }

    [[nodiscard]] LargeSpace& space() noexcept { return held_space_.space; }
    void check(TestRunnerCtx const& test) noexcept {
        alloc::LargeSpace::Census const facts = space().census();
        CRUCIBLE_TEST_ASSERT(test, facts.is_whole && facts.blocks == live_count_ && facts.returned == pushed_);
        CRUCIBLE_TEST_ASSERT(test, facts.framed_granules == held_);
    }
    [[nodiscard]] std::uint32_t count_frames(GranuleRun run) const noexcept {
        std::uint32_t frames = 0;
        for (std::uint32_t granule = run.first; granule != run.end(); ++granule)
            frames += has_frame_.at(Granule::mask(granule));
        return frames;
    }
    void set_frames(GranuleRun run, std::uint8_t state) noexcept {
        for (std::uint32_t granule = run.first; granule != run.end(); ++granule)
            has_frame_.set(Granule::mask(granule), state);
    }
    // One octave or all of them get a new emptiness.  The last value stands for a program that draws one for each block.
    void change_program() noexcept {
        std::uint32_t const emptiness = draws_.next_word() % (alloc::kEmptiest + 2);
        std::uint32_t const only = draws_.next_word() % (2 * kOctaves);
        for (core::Index<kOctaves> const octave : core::IndexRange<kOctaves>{})
            if (only >= kOctaves || only == octave.raw()) emptiness_.set(octave, emptiness);
    }
    void drain() noexcept {
        space().drain();
        pushed_ = 0;
    }

    void ask(GranuleRun run) noexcept {
        space().note_answer(run.count, space().habit(run.count).ask([this, run](std::uint32_t place) noexcept {
            return has_frame_.at(Granule::mask(run.first + alloc::granule_of_place(place, run.count))) != 0;
        }));
    }
    void take(TestRunnerCtx const& test) noexcept {
        // A program with few lengths takes a length again that it gave back a short time ago.
        std::uint32_t const count =
            has_few_lengths_ ? lengths_.at(LengthIndex::mask(draws_.next_word())) : draw_length();
        if (space().has_question(count)) {
            if (GranuleRun const kept = space().take_sample(); !kept.is_empty()) ask(kept);
        }
        alloc::OldRuns old{};
        GranuleRun run{};
        bool const is_short = draws_.next_word() % 2 == 0;
        alloc::ShortTake const same = is_short ? space().take_short(count, kOwnMark) : alloc::ShortTake{};
        if (same.end == alloc::ShortEnd::owned) {
            // Such a place has each frame, or the program knows it as one that can have old bytes.
            run = GranuleRun{same.first, count};
            old.add_run(run);
        } else {
            alloc::FreePlace place{};
            if (same.end == alloc::ShortEnd::placed) {
                place = space().place_of(same);
            } else {
                drain();
                place = space().take(count);
                if (place.is_empty()) place = space().take_top(space().find_top(count));
            }
            alloc::NewBlock const block = space().note_frames(static_cast<alloc::FreePlace&&>(place), old);
            run = block.run;
            held_ += block.fresh;
            if (same.end != alloc::ShortEnd::busy) space().end_turn();
        }
        CRUCIBLE_TEST_ASSERT(test, run.count == count && run.first >= kFirst && run.end() <= space().top());
        CRUCIBLE_TEST_ASSERT(test, space().top() <= kGranules && space().holds_block(run));
        for (std::uint32_t at = 0; at < live_count_; ++at)
            CRUCIBLE_TEST_ASSERT(test, !live_.at(LiveIndex::mask(at)).overlaps(run));
        // A zeroed take clears the old runs, so they cover each frame.
        std::uint32_t covered = 0;
        old.each([this, run, &covered](GranuleRun part) noexcept {
            std::uint32_t const end = core::min(part.end(), run.end());
            covered += count_frames(GranuleRun{part.first, end - part.first});
        });
        CRUCIBLE_TEST_ASSERT(test, covered == count_frames(run));
        slot_takes_ += space().written_in_slot(run.first) != 0 ? 1U : 0U;
        std::uint32_t const stated = emptiness_.at(
            core::Index<kOctaves>::mask(core::wrapping_narrow<std::uint32_t>(core::bit_width(count)) - 6));
        std::uint32_t const emptiness =
            stated > alloc::kEmptiest ? draws_.next_word() % (alloc::kEmptiest + 1) : stated;
        set_frames(GranuleRun{run.first, core::max(written_of(emptiness, count), std::uint32_t{1})}, 1);
        live_.set(LiveIndex::mask(live_count_++), run);
    }

    // The steps of the large blocks of the process before a give.
    void give(TestRunnerCtx const& test, std::uint32_t at) noexcept {
        GranuleRun const run = live_.at(LiveIndex::mask(at));
        live_.set(LiveIndex::mask(at), live_.at(LiveIndex::mask(--live_count_)));
        CRUCIBLE_TEST_ASSERT(test, space().holds_block(run));
        if (space().count_give(space().find_live(run))) {
            if (space().is_question_due(run.count) && space().tells_its_own_frames(run)) space().keep_sample(run);
            GranuleRun const due = space().frames_to_drop(run);
            // The kernel refuses one call of eight.
            bool const is_dropped = !due.is_empty() && draws_.next_word() % 8 != 0;
            std::uint32_t const moved = is_dropped && due.first == run.first ? move_to_end(due) : 0;
            space().start_slot(run, is_dropped ? due : GranuleRun{run.first, 0});
            if (is_dropped) {
                CRUCIBLE_TEST_ASSERT(test, due.first >= run.first && due.end() >= run.end());
                set_frames(due, 0);
                held_ -= due.count - moved;
                ++drops_;
            }
        } else {
            CRUCIBLE_TEST_ASSERT(test, space().frames_to_drop(run).is_empty());
        }
        if (draws_.next_word() % 8 == 0) {
            space().push(run);
            ++pushed_;
            return;
        }
        CRUCIBLE_TEST_ASSERT(test, space().try_give(run, kOwnMark) && !space().holds_block(run));
        pushed_ = 0;
    }
    // The pages of the first granules of a dying slot go to a place behind the last block, as LargeBlocks::move_to_end_ does
    // it.  One move of eight does not run, and the place goes back with no frame.
    [[nodiscard]] std::uint32_t move_to_end(GranuleRun due) noexcept {
        std::uint32_t const count = 1 + draws_.next_word() % due.count;
        if (count < alloc::kFewestGranules) return 0;
        drain();
        alloc::TopPlace const found = space().find_end(GranuleRun{due.first, count});
        if (found.is_empty() || found.end() > kGranules) return 0;
        alloc::FreePlace place = space().take_top(found);
        if (draws_.next_word() % 8 == 0) {
            space().put_back(static_cast<alloc::FreePlace&&>(place));
            return 0;
        }
        alloc::NoOldRuns old{};
        GranuleRun const to = space().note_frames(static_cast<alloc::FreePlace&&>(place), old).run;
        for (std::uint32_t at = 0; at != count; ++at)
            has_frame_.set(Granule::mask(to.first + at), has_frame_.at(Granule::mask(due.first + at)));
        space().give(to);
        ++moves_;
        return count;
    }
    // A thread of another node looks at a place and does not use it.
    void refuse_place() noexcept {
        drain();
        alloc::FreePlace place = space().take(alloc::kFewestGranules + draws_.next_word() % 1000);
        if (!place.is_empty()) space().put_back(static_cast<alloc::FreePlace&&>(place));
    }
    alloc::PassEnd step_pass(TestRunnerCtx const& test, std::uint32_t most) noexcept {
        drain();
        alloc::PassEnd const end = space().step_pass(most);
        // The kernel refuses one run of four, one bit for the rank of each run.
        std::uint32_t const refused = has_refusals_ ? draws_.next_word() & draws_.next_word() : 0U;
        std::uint32_t rank = 0;
        for (GranuleRun const& run : space().runs_in_call()) {
            for (std::uint32_t at = 0; at < live_count_; ++at)
                CRUCIBLE_TEST_ASSERT(test, !live_.at(LiveIndex::mask(at)).overlaps(run));
            if ((refused >> rank++ & 1U) != 0) continue;
            set_frames(run, 0);
            held_ -= run.count;
        }
        space().end_call([refused](std::size_t at) noexcept { return (refused >> at & 1U) != 0; });
        if (end == alloc::PassEnd::through) space().start_pass();
        return end;
    }

    PhiloxStream draws_;
    SlotSpace held_space_;
    core::FixedArray<std::uint8_t, kGranules> has_frame_{};
    core::FixedArray<GranuleRun, kMostLive> live_{};
    core::FixedArray<std::uint32_t, kOctaves> emptiness_{};
    core::FixedArray<std::uint32_t, kFewLengths> lengths_{};
    bool has_few_lengths_ = false;
    bool has_refusals_ = true;
    // One step of this many changes the habits.
    std::uint32_t steps_of_habit_ = 1;
    std::uint32_t live_count_ = 0;
    std::uint32_t pushed_ = 0;
    std::uint32_t held_ = 0;
    std::uint32_t slot_takes_ = 0;
    std::uint32_t drops_ = 0;
    std::uint32_t moves_ = 0;
};

// One long program of four ends its rooms in the middle.  The rooms of a program end one time, so there are many short
// programs.  Each of them ends its rooms at the first drop after a step of its own, while the notes of the blocks before the
// drop still serve.
void random_programs_keep_their_frames(TestRunnerCtx const& test) {
    constexpr std::uint32_t kPrograms = ::crucible::test::kIsUnderThreadSanitizer ? 4 : 32;
    constexpr std::uint32_t kSteps = 6000;
    constexpr std::uint32_t kShortPrograms = 16 * kPrograms;
    constexpr std::uint32_t kStepsBehindTheRooms = 120;
    std::uint32_t slot_takes = 0;
    std::uint32_t drops = 0;
    std::uint32_t moves = 0;
    for (std::uint32_t seed = 1; seed <= kPrograms + kShortPrograms; ++seed) {
        bool const is_short = seed > kPrograms;
        std::uint32_t const end_of_rooms = is_short ? 60 + seed % 300 : kSteps / 2;
        std::uint32_t const steps = is_short ? end_of_rooms + kStepsBehindTheRooms : kSteps;
        RandomProgram program{seed};
        for (std::uint32_t step = 0; step < steps; ++step) {
            if (!is_short && seed % 4 == 2 && step == end_of_rooms) program.end_rooms(test);
            std::uint32_t const drops_before = program.drops();
            program.step(test);
            if (is_short && step >= end_of_rooms && program.drops() != drops_before) program.end_rooms(test);
        }
        slot_takes += program.slot_takes();
        drops += program.drops();
        moves += program.moves();
        program.end_each_block(test);
    }
    // The programs reach the slots, the drops of their frames and the moves, so the asserts are about them too.
    CRUCIBLE_TEST_ASSERT(test, slot_takes > kPrograms * kSteps / 16 && drops > kPrograms && moves > kPrograms);
    pass(test, "  random_programs_keep_their_frames: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    slot_keeps_its_start(test);
    take_gets_the_slot_that_fits(test);
    long_slot_has_each_frame_of_a_short_block(test);
    old_frames_of_an_exact_place_go_away(test);
    habit_changes_after_the_drop(test);
    change_to_full_blocks_empties_the_slots(test);
    idle_slot_becomes_a_hole(test);
    frames_behind_a_live_block_go_back(test);
    full_block_answers_for_its_size_alone(test);
    first_slot_stands_at_the_noted_place(test);
    returned_frames_end_the_question(test);
    rooms_end_one_time(test);
    note_of_a_slot_tells_of_no_warm_place(test);
    granules_with_no_frame_stay_so_beside_a_warm_hole(test);
    wrong_count_finds_no_block(test);
    random_programs_keep_their_frames(test);
    pass(test, "test_alloc_large_slots: PASSED\n");
    return 0;
}
