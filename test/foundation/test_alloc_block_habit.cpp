// The habit of a program for its large blocks (foundation/alloc/BlockHabit.h), with blocks that are only a count of granules
// and a count of the written ones.
//
//   - For each count of a block, the habit of round parts covers the written granules, and at most two times as many.
//   - The fullest of the first blocks gives the habit, and a full one ends the first questions.
//   - A fuller block changes a known habit within two questions, for each pair of parts.
//   - Emptier blocks change it only with the whole row of answers, and one block of the habit starts the row again.
//   - The wait between two questions doubles up to its end, which is later for full blocks.
//   - An answer that agrees takes one question, and no answer takes more than four.
//   - A habit whose next question is due keeps its part and its row.

#include <foundation/alloc/BlockHabit.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>

#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using alloc::BlockHabit;

constexpr std::uint32_t kLeastCount = 32;
constexpr std::uint32_t kMostCount = 16384;
constexpr std::uint32_t kPartCount = alloc::kEmptiest + 1;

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

[[nodiscard]] std::uint32_t count_gives(BlockHabit habit) noexcept {
    std::uint32_t gives = 0;
    for (; !habit.is_question_due(); habit = habit.after_give())
        ++gives;
    return gives;
}

// The known habit of a program whose blocks all have the emptiness.
[[nodiscard]] BlockHabit learn(TestRunnerCtx const& test, std::uint32_t emptiness, std::uint32_t count) noexcept {
    BlockHabit habit{};
    for (std::uint32_t block = 0; block < BlockHabit::kFirstAnswers && !habit.is_known(); ++block) {
        CRUCIBLE_TEST_ASSERT(test, habit.is_question_due());
        habit = ask_about(habit, written_of(emptiness, count), count).answer.habit;
    }
    CRUCIBLE_TEST_ASSERT(test, habit.is_known() && habit.emptiness() == emptiness);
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
    constexpr std::uint32_t kCount = 1024;
    BlockHabit const unknown{};
    CRUCIBLE_TEST_ASSERT(test, !unknown.is_known() && unknown.fills_blocks() && unknown.is_question_due());
    for (std::uint32_t fullest = 1; fullest < kPartCount; ++fullest) {
        for (std::uint32_t at = 0; at < BlockHabit::kFirstAnswers; ++at) {
            BlockHabit habit{};
            for (std::uint32_t block = 0; block < BlockHabit::kFirstAnswers; ++block) {
                CRUCIBLE_TEST_ASSERT(test, !habit.is_known() && habit.is_question_due());
                std::uint32_t const emptiness = block == at ? fullest : alloc::kEmptiest;
                habit = ask_about(habit, written_of(emptiness, kCount), kCount).answer.habit;
            }
            CRUCIBLE_TEST_ASSERT(test, habit.is_known() && habit.emptiness() == fullest);
        }
    }
    BlockHabit const full = ask_about(BlockHabit{}, kCount, kCount).answer.habit;
    CRUCIBLE_TEST_ASSERT(test, full.is_known() && full.fills_blocks() && count_gives(full) == BlockHabit::kMostWait);
    pass(test, "  fullest_first_block_counts: PASSED\n");
}

void fuller_block_changes_the_habit(TestRunnerCtx const& test) {
    constexpr std::uint32_t kCount = 1024;
    for (std::uint32_t before = 1; before < kPartCount; ++before) {
        for (std::uint32_t after = 0; after < before; ++after) {
            for (std::uint32_t agreed = 0; agreed < 3; ++agreed) {
                BlockHabit habit = learn(test, before, kCount);
                for (std::uint32_t block = 0; block < agreed; ++block)
                    habit = ask_about(habit, written_of(before, kCount), kCount).answer.habit;
                Asked asked = ask_about(habit, written_of(after, kCount), kCount);
                if (!asked.answer.is_fuller) asked = ask_about(asked.answer.habit, written_of(after, kCount), kCount);
                CRUCIBLE_TEST_ASSERT(test, asked.answer.is_fuller && asked.answer.habit.emptiness() == after);
                CRUCIBLE_TEST_ASSERT(test, asked.questions <= 4);
            }
        }
    }
    pass(test, "  fuller_block_changes_the_habit: PASSED\n");
}

void emptier_blocks_need_a_whole_row(TestRunnerCtx const& test) {
    constexpr std::uint32_t kCount = 1024;
    for (std::uint32_t before = 0; before + 1 < kPartCount; ++before) {
        for (std::uint32_t after = before + 1; after < kPartCount; ++after) {
            std::uint32_t const full = written_of(before, kCount);
            std::uint32_t const empty = written_of(after, kCount);
            BlockHabit habit = learn(test, before, kCount);
            // The side of the first question can be the one behind the part, which tells nothing about an emptier block.
            BlockHabit row = ask_about(habit, empty, kCount).answer.habit;
            if (count_gives(row) > 3) row = ask_about(row, empty, kCount).answer.habit;
            BlockHabit broken = row;
            for (std::uint32_t block = 2; block < BlockHabit::kMostAnswers; ++block) {
                CRUCIBLE_TEST_ASSERT(test, row.emptiness() == before && count_gives(row) == 3);
                broken = ask_about(row, full, kCount).answer.habit;
                CRUCIBLE_TEST_ASSERT(test, broken.emptiness() == before && count_gives(broken) > 3);
                row = ask_about(row, empty, kCount).answer.habit;
            }
            CRUCIBLE_TEST_ASSERT(test, row.emptiness() == before);
            Asked const last = ask_about(row, empty, kCount);
            CRUCIBLE_TEST_ASSERT(test, last.answer.habit.emptiness() == after && !last.answer.is_fuller);
            CRUCIBLE_TEST_ASSERT(test, last.questions <= 4);
            // The row with a block of the habit in it starts again.
            for (std::uint32_t block = 0; block + 1 < BlockHabit::kMostAnswers; ++block)
                broken = ask_about(broken, empty, kCount).answer.habit;
            CRUCIBLE_TEST_ASSERT(test, broken.emptiness() == before);
        }
    }
    pass(test, "  emptier_blocks_need_a_whole_row: PASSED\n");
}

void waits_double_up_to_their_end(TestRunnerCtx const& test) {
    constexpr std::uint32_t kCount = 1024;
    for (std::uint32_t emptiness = 0; emptiness < kPartCount; ++emptiness) {
        BlockHabit habit = learn(test, emptiness, kCount);
        std::uint32_t const most = emptiness == 0 ? BlockHabit::kMostWaitOfFull : BlockHabit::kMostWait;
        std::uint32_t wait = count_gives(habit);
        for (std::uint32_t block = 0; block < 16; ++block) {
            Asked const asked = ask_about(habit, written_of(emptiness, kCount), kCount);
            CRUCIBLE_TEST_ASSERT(test, asked.questions == 1 && !asked.answer.is_fuller);
            habit = asked.answer.habit;
            std::uint32_t const longer = count_gives(habit);
            CRUCIBLE_TEST_ASSERT(test, longer == core::min(most, 2 * wait + 7));
            wait = longer;
        }
        CRUCIBLE_TEST_ASSERT(test, wait == most);
    }
    pass(test, "  waits_double_up_to_their_end: PASSED\n");
}

void due_question_keeps_the_rest(TestRunnerCtx const& test) {
    constexpr std::uint32_t kCount = 1024;
    for (std::uint32_t emptiness = 0; emptiness < kPartCount; ++emptiness) {
        BlockHabit const habit =
            ask_about(learn(test, emptiness, kCount), written_of(emptiness, kCount), kCount).answer.habit;
        CRUCIBLE_TEST_ASSERT(test, !habit.is_question_due());
        BlockHabit const due = habit.with_question_due();
        CRUCIBLE_TEST_ASSERT(test, due.is_question_due() && due.is_known() && due.emptiness() == emptiness);
        CRUCIBLE_TEST_ASSERT(test, due.after_give() == due);
        // The next wait goes on from the one before.
        BlockHabit const next = ask_about(due, written_of(emptiness, kCount), kCount).answer.habit;
        CRUCIBLE_TEST_ASSERT(test,
                             count_gives(next) > count_gives(habit) || count_gives(next) == BlockHabit::kMostWait);
    }
    pass(test, "  due_question_keeps_the_rest: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    part_covers_the_writes(test);
    fullest_first_block_counts(test);
    fuller_block_changes_the_habit(test);
    emptier_blocks_need_a_whole_row(test);
    waits_double_up_to_their_end(test);
    due_question_keeps_the_rest(test);
    pass(test, "test_alloc_block_habit: PASSED\n");
    return 0;
}
