// The habit of a program for its large blocks and the wait until the next question (foundation/alloc/BlockHabit.h), with
// blocks that are only a count of granules and a count of the written ones.
//
//   - For each count of a block, the habit of round parts covers the written granules, and at most two times as many.
//   - The fullest of the first blocks gives the habit, and a full one ends the first questions.
//   - A fuller block changes a settled habit within two questions, for each pair of parts.
//   - A fuller block corrects a young habit at once, and that is no change of the program.
//   - Emptier blocks change it only with the whole row of answers, and one block of the habit starts the row again.
//   - An answer that agrees takes one question, as the first answer about a full block.  No answer takes more than five.
//   - Only a known habit of emptier blocks that turned full has the mark of that, and it keeps the mark while blocks agree.
//   - The wait between two questions doubles up to its end.  A row of emptier blocks asks soon and keeps the wait.
//   - A give that keeps its block for the next take ends the questions of the gives until the answer.  A mark with no block
//     sends the next take to the questions too.
//   - After a fuller block, the close gives ask only for habits of emptier blocks, and they end.

#include <foundation/alloc/BlockHabit.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>
#include <foundation/core/Compare.h>

#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using alloc::BlockHabit;
using alloc::HabitChange;
using alloc::QuestionWait;

constexpr std::uint32_t kLeastCount = 32;
constexpr std::uint32_t kMostCount = 16384;
constexpr std::uint32_t kPartCount = alloc::kEmptiest + 1;
// The count of the blocks where one length is enough.
constexpr std::uint32_t kCount = 1024;

// The granules of a block that a program with this emptiness writes.
[[nodiscard]] constexpr std::uint32_t written_of(std::uint32_t emptiness, std::uint32_t count) noexcept {
    if (emptiness == 0) return count;
    if (emptiness == 1) return count - count / 4;
    return emptiness == alloc::kEmptiest ? 1 : count >> (emptiness - 1);
}

// The answer about one block, and the questions that it took.
struct Asked final {
    alloc::HabitAnswer answer{};
    std::uint32_t questions = 0;
};
[[nodiscard]] Asked ask_about(BlockHabit habit, std::uint32_t written, std::uint32_t count) noexcept {
    Asked asked{};
    asked.answer = habit.ask([&asked, written, count](std::uint32_t place) noexcept {
        ++asked.questions;
        return alloc::granule_of_place(place, count) < written;
    });
    return asked;
}
[[nodiscard]] Asked ask_part(BlockHabit habit, std::uint32_t emptiness) noexcept {
    return ask_about(habit, written_of(emptiness, kCount), kCount);
}

// The settled habit of a program whose blocks all have the emptiness.
[[nodiscard]] BlockHabit learn(TestRunnerCtx const& test, std::uint32_t emptiness, std::uint32_t count) noexcept {
    BlockHabit habit{};
    for (std::uint32_t block = 0; !habit.is_settled(); ++block) {
        CRUCIBLE_TEST_ASSERT(test, block < BlockHabit::kFirstAnswers + BlockHabit::kYoungAnswers);
        CRUCIBLE_TEST_ASSERT(test, habit.is_known() == (block >= BlockHabit::kFirstAnswers));
        Asked const asked = ask_about(habit, written_of(emptiness, count), count);
        CRUCIBLE_TEST_ASSERT(test, asked.answer.change == (emptiness == 0 ? HabitChange::fills : HabitChange::learns));
        habit = asked.answer.habit;
    }
    CRUCIBLE_TEST_ASSERT(test, habit.is_known() && habit.emptiness() == emptiness && !habit.has_turned_full());
    CRUCIBLE_TEST_ASSERT(test, habit.needs_look() == (emptiness != 0));
    return habit;
}

void part_covers_the_writes(TestRunnerCtx const& test) {
    for (std::uint32_t count = kLeastCount; count <= kMostCount; count = count < 256 ? count + 1 : count + count / 7) {
        for (std::uint32_t emptiness = 0; emptiness < kPartCount; ++emptiness) {
            // The shortest blocks have one granule in a sixteenth and in the last part.
            std::uint32_t const written = written_of(emptiness, count);
            if (emptiness == alloc::kEmptiest - 1 && written <= 2) continue;
            BlockHabit const habit = learn(test, emptiness, count);
            CRUCIBLE_TEST_ASSERT(test, habit.written_part(count) == written);
            CRUCIBLE_TEST_ASSERT(test, habit.fills_blocks() == (emptiness == 0));
        }
        // A tenth is no round part, and the next longer part covers it.
        std::uint32_t const tenth = count / 10;
        BlockHabit habit{};
        for (std::uint32_t block = 0; block < BlockHabit::kFirstAnswers; ++block)
            habit = ask_about(habit, tenth, count).answer.habit;
        CRUCIBLE_TEST_ASSERT(test, habit.is_known() && habit.written_part(count) >= tenth);
        CRUCIBLE_TEST_ASSERT(test, habit.written_part(count) <= 2 * tenth);
    }
    pass(test, "  part_covers_the_writes: PASSED\n");
}

void fullest_first_block_counts(TestRunnerCtx const& test) {
    BlockHabit const unknown{};
    CRUCIBLE_TEST_ASSERT(test, !unknown.is_known() && unknown.fills_blocks() && unknown.needs_look());
    for (std::uint32_t fullest = 1; fullest < kPartCount; ++fullest) {
        for (std::uint32_t at = 0; at < BlockHabit::kFirstAnswers; ++at) {
            BlockHabit habit{};
            for (std::uint32_t block = 0; block < BlockHabit::kFirstAnswers; ++block) {
                CRUCIBLE_TEST_ASSERT(test, !habit.is_known());
                habit = ask_part(habit, block == at ? fullest : alloc::kEmptiest).answer.habit;
            }
            CRUCIBLE_TEST_ASSERT(test, habit.is_known() && habit.emptiness() == fullest);
        }
    }
    // A full block ends the first questions, also behind an empty one.
    BlockHabit const full = ask_part(ask_part(BlockHabit{}, alloc::kEmptiest).answer.habit, 0).answer.habit;
    CRUCIBLE_TEST_ASSERT(test, full.is_settled() && full.fills_blocks() && full.has_turned_full());
    // With no answer before it, no block stands in a slot, so no later give needs a look.
    Asked const first = ask_part(BlockHabit{}, 0);
    CRUCIBLE_TEST_ASSERT(test, first.questions == 1 && first.answer.habit == BlockHabit::of_full_blocks());
    CRUCIBLE_TEST_ASSERT(test, unknown.has_no_answer() && !full.has_no_answer() && !first.answer.habit.needs_look());
    pass(test, "  fullest_first_block_counts: PASSED\n");
}

void fuller_block_changes_the_habit(TestRunnerCtx const& test) {
    for (std::uint32_t before = 1; before < kPartCount; ++before) {
        for (std::uint32_t after = 0; after < before; ++after) {
            for (std::uint32_t agreed = 0; agreed < 3; ++agreed) {
                BlockHabit habit = learn(test, before, kCount);
                for (std::uint32_t block = 0; block < agreed; ++block)
                    habit = ask_part(habit, before).answer.habit;
                Asked asked = ask_part(habit, after);
                if (asked.answer.change != HabitChange::fuller) {
                    CRUCIBLE_TEST_ASSERT(test, asked.answer.change == HabitChange::agrees);
                    asked = ask_part(asked.answer.habit, after);
                }
                BlockHabit const fuller = asked.answer.habit;
                CRUCIBLE_TEST_ASSERT(test, asked.answer.change == HabitChange::fuller && asked.questions <= 5);
                CRUCIBLE_TEST_ASSERT(test, fuller.is_known() && fuller.emptiness() == after);
                CRUCIBLE_TEST_ASSERT(test, fuller.has_turned_full() == (after == 0));
            }
        }
    }
    pass(test, "  fuller_block_changes_the_habit: PASSED\n");
}

// Some empty blocks can come first in a program that fills others.  A fuller block then corrects the habit of its octave,
// and the program did not change.
void young_habit_is_corrected(TestRunnerCtx const& test) {
    for (std::uint32_t after = 0; after < alloc::kEmptiest; ++after) {
        for (std::uint32_t at = 0; at < BlockHabit::kYoungAnswers; ++at) {
            BlockHabit habit{};
            for (std::uint32_t block = 0; block < BlockHabit::kFirstAnswers + at; ++block)
                habit = ask_part(habit, alloc::kEmptiest).answer.habit;
            CRUCIBLE_TEST_ASSERT(test,
                                 habit.is_known() && !habit.is_settled() && habit.emptiness() == alloc::kEmptiest);
            Asked const asked = ask_part(habit, after);
            BlockHabit const right = asked.answer.habit;
            CRUCIBLE_TEST_ASSERT(test, asked.answer.change == (after == 0 ? HabitChange::fuller : HabitChange::learns));
            CRUCIBLE_TEST_ASSERT(test, right.is_known() && right.emptiness() == after);
            CRUCIBLE_TEST_ASSERT(test, right.has_turned_full() == (after == 0) && right.needs_look());
            CRUCIBLE_TEST_ASSERT(test, asked.questions <= 5);
        }
    }
    pass(test, "  young_habit_is_corrected: PASSED\n");
}

void turned_habit_keeps_its_mark(TestRunnerCtx const& test) {
    BlockHabit turned = learn(test, 3, kCount);
    while (!turned.has_turned_full())
        turned = ask_part(turned, 0).answer.habit;
    CRUCIBLE_TEST_ASSERT(test, turned != learn(test, 0, kCount) && turned.needs_look() && turned.is_settled());
    for (std::uint32_t block = 0; block < 3; ++block)
        turned = ask_part(turned, 0).answer.habit;
    CRUCIBLE_TEST_ASSERT(test, turned.has_turned_full());
    // The mark also stays in a row of emptier blocks, and it ends with the habit.
    for (std::uint32_t block = 0; block + 1 < BlockHabit::kMostAnswers; ++block)
        turned = ask_part(turned, 3).answer.habit;
    CRUCIBLE_TEST_ASSERT(test, turned.has_turned_full() && turned.fills_blocks());
    turned = ask_part(turned, 3).answer.habit;
    CRUCIBLE_TEST_ASSERT(test, turned.emptiness() == 3 && !turned.has_turned_full());
    pass(test, "  turned_habit_keeps_its_mark: PASSED\n");
}

void emptier_blocks_need_a_whole_row(TestRunnerCtx const& test) {
    for (std::uint32_t before = 0; before + 1 < kPartCount; ++before) {
        for (std::uint32_t after = before + 1; after < kPartCount; ++after) {
            // The side of the first question can be the one behind the part, which tells nothing about an emptier block.
            Asked begun = ask_part(learn(test, before, kCount), after);
            if (begun.answer.change == HabitChange::agrees) begun = ask_part(begun.answer.habit, after);
            CRUCIBLE_TEST_ASSERT(test, begun.answer.change == HabitChange::doubts);
            BlockHabit row = begun.answer.habit;
            BlockHabit broken = row;
            for (std::uint32_t block = 2; block < BlockHabit::kMostAnswers; ++block) {
                CRUCIBLE_TEST_ASSERT(test, ask_part(row, before).answer.change == HabitChange::agrees);
                broken = ask_part(row, before).answer.habit;
                Asked const next = ask_part(row, after);
                CRUCIBLE_TEST_ASSERT(test, next.answer.change == HabitChange::doubts && next.questions == 1);
                row = next.answer.habit;
                CRUCIBLE_TEST_ASSERT(test, row.emptiness() == before && broken.emptiness() == before);
            }
            Asked const last = ask_part(row, after);
            CRUCIBLE_TEST_ASSERT(test, last.answer.change == HabitChange::emptier && last.questions <= 5);
            CRUCIBLE_TEST_ASSERT(test, last.answer.habit.is_known() && last.answer.habit.emptiness() == after);
            // The row with a block of the habit in it starts again.
            for (std::uint32_t block = 0; block + 1 < BlockHabit::kMostAnswers; ++block)
                broken = ask_part(broken, after).answer.habit;
            CRUCIBLE_TEST_ASSERT(test, broken.emptiness() == before);
        }
    }
    pass(test, "  emptier_blocks_need_a_whole_row: PASSED\n");
}

void answer_that_agrees_takes_one_question(TestRunnerCtx const& test) {
    for (std::uint32_t emptiness = 0; emptiness < kPartCount; ++emptiness) {
        BlockHabit habit = learn(test, emptiness, kCount);
        for (std::uint32_t block = 0; block < 4; ++block) {
            Asked const asked = ask_part(habit, emptiness);
            CRUCIBLE_TEST_ASSERT(test, asked.questions == 1 && asked.answer.change == HabitChange::agrees);
            habit = asked.answer.habit;
            CRUCIBLE_TEST_ASSERT(test, habit.emptiness() == emptiness);
        }
    }
    pass(test, "  answer_that_agrees_takes_one_question: PASSED\n");
}

// The gives until a block with the habit is one to ask about.
[[nodiscard]] std::uint32_t count_gives(QuestionWait wait, BlockHabit habit) noexcept {
    std::uint32_t gives = 0;
    for (; !wait.is_due(habit) && gives <= QuestionWait::kMostWaitOfFull; wait = wait.after_give())
        ++gives;
    return gives;
}
[[nodiscard]] QuestionWait after_gives(QuestionWait wait, std::uint32_t gives) noexcept {
    for (std::uint32_t give = 0; give < gives; ++give)
        wait = wait.after_give();
    return wait;
}

void waits_double_up_to_their_end(TestRunnerCtx const& test) {
    BlockHabit const empty = learn(test, alloc::kEmptiest, kCount);
    BlockHabit const full = learn(test, 0, kCount);
    CRUCIBLE_TEST_ASSERT(test, QuestionWait{}.is_due(empty) && QuestionWait{}.is_due(full));
    CRUCIBLE_TEST_ASSERT(test, QuestionWait{}.after_give() == QuestionWait{} && !QuestionWait{}.is_close());
    for (std::uint32_t const most :
         core::FixedArray<std::uint32_t, 2>{QuestionWait::kMostWait, QuestionWait::kMostWaitOfFull}) {
        QuestionWait wait{};
        std::uint32_t before = 0;
        for (std::uint32_t answer = 0; answer < 16; ++answer) {
            wait = after_gives(wait, count_gives(wait, empty)).after_answer(empty, HabitChange::agrees, most);
            std::uint32_t const longer = count_gives(wait, empty);
            CRUCIBLE_TEST_ASSERT(test,
                                 longer == core::min(most, 2 * before + 191) && longer == count_gives(wait, full));
            CRUCIBLE_TEST_ASSERT(test, wait.is_running() && wait.is_due(BlockHabit{}));
            before = longer;
        }
        CRUCIBLE_TEST_ASSERT(test, before == most);
        // A row asks soon, and the next answer that agrees goes on with the wait from before.
        QuestionWait row = after_gives(wait, most);
        for (std::uint32_t answer = 0; answer < 5; ++answer) {
            row = row.after_answer(empty, HabitChange::doubts, most);
            CRUCIBLE_TEST_ASSERT(test, count_gives(row, full) == 3);
            row = after_gives(row, 3);
        }
        CRUCIBLE_TEST_ASSERT(test, count_gives(row.after_answer(empty, HabitChange::agrees, most), full) == most);
        CRUCIBLE_TEST_ASSERT(test, count_gives(row.after_answer(empty, HabitChange::emptier, most), full) == 191);
    }
    QuestionWait const filled =
        QuestionWait{}.after_answer(BlockHabit{}, HabitChange::fills, QuestionWait::kMostWaitOfFull);
    CRUCIBLE_TEST_ASSERT(test, count_gives(filled, full) == QuestionWait::kMostWait);
    pass(test, "  waits_double_up_to_their_end: PASSED\n");
}

// The first answer of a size comes at once.  The sizes that learn share the early questions, and then one give in 192 asks.
void learning_sizes_share_the_early_questions(TestRunnerCtx const& test) {
    BlockHabit const young = ask_part(BlockHabit{}, 2).answer.habit;
    CRUCIBLE_TEST_ASSERT(test, !young.is_settled() && !young.has_no_answer());
    constexpr std::uint32_t kMost = QuestionWait::kMostWait;
    QuestionWait wait{};
    for (std::uint32_t question = 0; question < QuestionWait::kEarlyQuestions; ++question) {
        CRUCIBLE_TEST_ASSERT(test, wait.is_due(young) && wait.is_due(BlockHabit{}));
        wait = wait.after_give().after_sample(young).after_answer(young, HabitChange::learns, kMost);
        CRUCIBLE_TEST_ASSERT(test, !wait.has_sample() && wait.is_running());
    }
    // The wait runs since the first answer, so its gives count for the next question.
    CRUCIBLE_TEST_ASSERT(test, count_gives(wait, young) == kMost - (QuestionWait::kEarlyQuestions - 1));
    CRUCIBLE_TEST_ASSERT(test, wait.is_due(BlockHabit{}));
    std::uint32_t questions = 0;
    for (std::uint32_t give = 0; give < 20 * (kMost + 1); ++give) {
        if (wait.is_due(young)) {
            ++questions;
            wait = wait.after_sample(young).after_answer(young, HabitChange::learns, kMost);
        }
        wait = wait.after_give();
    }
    CRUCIBLE_TEST_ASSERT(test, questions <= 21 && questions >= 20);
    // The answers about settled sizes take no early question, and a turn to fuller blocks gives all of them back.
    BlockHabit const empty = learn(test, 2, kCount);
    QuestionWait settled{};
    for (std::uint32_t answer = 0; answer < 40; ++answer)
        settled = settled.after_answer(empty, HabitChange::agrees, kMost);
    CRUCIBLE_TEST_ASSERT(test, settled.is_running() && settled.is_due(young));
    QuestionWait turned = wait.after_answer(empty, HabitChange::fuller, kMost);
    turned = after_gives(turned, QuestionWait::kCloseGives).after_answer(empty, HabitChange::agrees, kMost);
    CRUCIBLE_TEST_ASSERT(test, turned.is_running() && turned.is_due(young));
    pass(test, "  learning_sizes_share_the_early_questions: PASSED\n");
}

// A due give keeps its block, and no later give asks until the answer of a take comes.
void kept_block_holds_the_question(TestRunnerCtx const& test) {
    BlockHabit const empty = learn(test, 2, kCount);
    constexpr std::uint32_t kMost = QuestionWait::kMostWaitOfFull;
    QuestionWait const agreed = QuestionWait{}.after_answer(empty, HabitChange::agrees, kMost);
    CRUCIBLE_TEST_ASSERT(test, count_gives(agreed, empty) == 191 && !agreed.has_sample());
    QuestionWait const kept = after_gives(agreed, 191).after_sample(empty);
    CRUCIBLE_TEST_ASSERT(test, kept.has_sample() && kept.is_running() && !kept.is_due(empty) && !kept.is_close());
    CRUCIBLE_TEST_ASSERT(test, kept.is_due(BlockHabit{}));
    // A kept block whose pages went back gives no answer.  The next give keeps another one, and the wait goes on behind it.
    QuestionWait const lost = kept.after_loss();
    CRUCIBLE_TEST_ASSERT(test, !lost.has_sample() && !lost.is_running() && lost.is_due(empty));
    // A mark sends the next take to the questions as a kept block does, and that take finds no block.
    QuestionWait const marked = agreed.after_mark();
    CRUCIBLE_TEST_ASSERT(test, marked.has_sample() && marked.after_loss() == lost && kept.after_mark() == kept);
    CRUCIBLE_TEST_ASSERT(test, count_gives(lost.after_answer(empty, HabitChange::agrees, kMost), empty) == 573);
    // With no take for a long time, the next give keeps a block again.
    CRUCIBLE_TEST_ASSERT(test, count_gives(kept, empty) == QuestionWait::kMostWaitOfFull);
    CRUCIBLE_TEST_ASSERT(test, after_gives(kept, QuestionWait::kMostWaitOfFull + 5).after_sample(empty) == kept);
    // A kept block of an unknown habit, or of the close gives, leaves the wait as it is.
    QuestionWait const learned = after_gives(agreed, 9).after_sample(BlockHabit{});
    CRUCIBLE_TEST_ASSERT(test, learned.has_sample() && count_gives(learned, empty) == 182);
    QuestionWait const answered = learned.after_answer(BlockHabit{}, HabitChange::learns, kMost);
    CRUCIBLE_TEST_ASSERT(test, !answered.has_sample() && count_gives(answered, empty) == 182);
    QuestionWait const near = agreed.after_answer(empty, HabitChange::fuller, kMost);
    QuestionWait const sampled = near.after_give().after_sample(empty);
    CRUCIBLE_TEST_ASSERT(test, sampled.has_sample() && sampled.is_close() && sampled.is_due(empty));
    CRUCIBLE_TEST_ASSERT(test, sampled.after_answer(empty, HabitChange::agrees, kMost) == near.after_give());
    for (std::uint32_t const gives : core::FixedArray<std::uint32_t, 3>{0, 1, QuestionWait::kMostWaitOfFull}) {
        QuestionWait const later = after_gives(kept, gives);
        QuestionWait const next = later.after_answer(empty, HabitChange::agrees, kMost);
        CRUCIBLE_TEST_ASSERT(test, !next.has_sample() && count_gives(next, empty) == 573);
        QuestionWait const close = later.after_answer(empty, HabitChange::fuller, kMost);
        CRUCIBLE_TEST_ASSERT(test, !close.has_sample() && close.is_close());
    }
    pass(test, "  kept_block_holds_the_question: PASSED\n");
}

void close_gives_ask_for_emptier_habits(TestRunnerCtx const& test) {
    BlockHabit const empty = learn(test, 2, kCount);
    BlockHabit const full = learn(test, 0, kCount);
    QuestionWait agreed{};
    for (std::uint32_t answer = 0; answer < 8; ++answer)
        agreed = agreed.after_answer(empty, HabitChange::agrees, QuestionWait::kMostWait);
    QuestionWait close = agreed.after_answer(empty, HabitChange::fuller, QuestionWait::kMostWait);
    for (std::uint32_t give = 0; give < QuestionWait::kCloseGives; ++give) {
        CRUCIBLE_TEST_ASSERT(test, close.is_due(empty) && !close.is_due(full) && close.is_due(BlockHabit{}));
        // The other answers of this time change nothing, so the gives alone end it.
        CRUCIBLE_TEST_ASSERT(test, close.after_answer(empty, HabitChange::agrees, QuestionWait::kMostWait) == close);
        CRUCIBLE_TEST_ASSERT(test, close.after_answer(empty, HabitChange::doubts, QuestionWait::kMostWait) == close);
        close = close.after_give();
    }
    CRUCIBLE_TEST_ASSERT(test, close.is_due(empty) && close.is_due(full));
    QuestionWait const next = close.after_answer(empty, HabitChange::agrees, QuestionWait::kMostWait);
    CRUCIBLE_TEST_ASSERT(test, count_gives(next, full) == QuestionWait::kMostWait);
    pass(test, "  close_gives_ask_for_emptier_habits: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    part_covers_the_writes(test);
    fullest_first_block_counts(test);
    fuller_block_changes_the_habit(test);
    young_habit_is_corrected(test);
    turned_habit_keeps_its_mark(test);
    emptier_blocks_need_a_whole_row(test);
    answer_that_agrees_takes_one_question(test);
    waits_double_up_to_their_end(test);
    learning_sizes_share_the_early_questions(test);
    kept_block_holds_the_question(test);
    close_gives_ask_for_emptier_habits(test);
    pass(test, "test_alloc_block_habit: PASSED\n");
    return 0;
}
