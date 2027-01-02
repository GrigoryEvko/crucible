#pragma once

// The habit of a program for its large blocks: which part of a block it writes, from the start of the block on.
//
//   BlockHabit                  the habit for the blocks of one power of two of the size
//     habit.fills_blocks()      true when the program writes more than three quarters of a block, and for an unknown habit
//     habit.written_part(count) the granules of a block of the count that the program writes, at most
//     BlockHabit::of_full_blocks()
//                               the known habit of a program that fills its blocks
//     habit.is_known()          true after the first answers
//     habit.is_settled()        true when also the look for a wrong start is over
//     habit.has_turned_full()   true when the habit of emptier blocks changed to full ones
//     habit.needs_look()        false for a known habit of full blocks that was never another one
//     habit.ask(is_written)     the habit after a question about one block, and what the answer did (HabitAnswer)
//   granule_of_place(place, count)
//                               the granule of a block that a question at the place is about
//   QuestionWait                the gives of a space until its next question
//     wait.is_due(habit)        true when the next given block, which has the habit, is one to ask about
//     wait.is_running()         true when that question is some gives away for each habit
//     wait.after_sample(habit)  the wait after a give kept its block, which has the habit, for the question of the next take
//     wait.has_sample()         true until the answer about that block
//     wait.after_loss()         the wait when nobody can ask about that block any more
//     wait.after_give()         the wait with one give fewer
//     wait.after_answer(change, most)
//                               the wait that the answer sets, which is not longer than most
//
// Places
//   A question is about one page: did the program write it?  The places of a block stand behind its first granule, and a
//   little behind a sixteenth, an eighth, a quarter, a half and three quarters of it.  Programs write round parts such as a
//   half, so a place stands an eighth of its part behind that part.  Some written places in a row and then the others with
//   no write give the emptiness of a block, from 0 for a full one up to kEmptiest for one granule.
//
// Learning
//   The first kFirstAnswers blocks give the habit, and the fullest one of them counts.  A full one ends these questions.
//   The first blocks can be empty ones by chance in a program that fills others.  So a new habit of emptier blocks is
//   young: each of the next kYoungAnswers blocks is asked about too, and a fuller one corrects the habit.
//   After that, a fuller block changes the habit at once, and an emptier one only does with kMostAnswers such answers in a
//   row.  The two errors have different costs.  A program that fills its blocks and gets slots (foundation/alloc/LargeSpace.h)
//   can hold two times the memory.  One that leaves its blocks empty and gets exact places takes page faults.
//
// Waits
//   A question is a call of the kernel, and it takes as long as some ten takes.  With cold caches it takes ten times longer.
//   So the wait between two of them counts the gives of the space, for all sizes together, and each answer that agrees
//   makes it two times longer.  With empty blocks it ends at kMostWait, so fewer than one step in a hundred asks.  With full
//   blocks it ends at kMostWaitOfFull, because the exact places stay good for such a program also when its blocks get
//   emptier: they have frames then.
//   A take has more time than a give, and some callers need a give with no call of the kernel, such as the end of an arena.
//   So a give only keeps its block (after_sample), and the next take asks about it.  The pages of a free block still tell
//   what the program wrote, until a step of the purge returns some.  Then the next give keeps another block (after_loss).
//   A program changes as a whole.  So after a fuller block, the next kCloseGives gives are close: each block with a habit
//   of emptier blocks is asked about.
//   A block with a habit of full ones is not, because many questions find a row of empty blocks by chance too.
//   No clock is in this rule, so the same program gets the same places again.
//
// This header is in the layer F0_primitives of utils/rule-table.txt.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>

#include <cstdint>

namespace foundation::alloc {

// The emptiness of a block with one written granule or none, which is also the count of the places.
inline constexpr std::uint32_t kEmptiest = 6;

// The first granule of the place, for a block of at least 32 granules.
[[nodiscard]] constexpr std::uint32_t granule_of_place(std::uint32_t place, std::uint32_t count) noexcept {
    if (place == 0) return 1;
    std::uint32_t const part = place == kEmptiest - 1 ? count - count / 4 : count >> (kEmptiest - 1 - place);
    return part + part / 8;
}

// What an answer did to a habit.
enum class HabitChange : std::uint8_t {
    // An answer about an unknown or a young habit.
    learns,
    // A first answer about a full block, which is the last one.
    fills,
    agrees,
    // An emptier block, with too few of them in a row to change the habit.
    doubts,
    fuller,
    emptier,
};

struct HabitAnswer;

class BlockHabit final {
public:
    static constexpr std::uint32_t kFirstAnswers = 4;
    static constexpr std::uint32_t kMostAnswers = 7;
    static constexpr std::uint32_t kYoungAnswers = 8;

    // An unknown habit, whose word is zero.
    constexpr BlockHabit() noexcept = default;
    [[nodiscard]] static constexpr BlockHabit of_full_blocks() noexcept { return BlockHabit{0, 0, kKnown}; }

    [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_known() const noexcept { return (word_ & kKnown) != 0; }
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool fills_blocks() const noexcept { return emptiness() == 0; }
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool has_turned_full() const noexcept {
        return (word_ & (kSide | kEmptyBits)) == kSide;
    }
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_settled() const noexcept {
        return (word_ & (kKnown | kYoungBits)) == kKnown;
    }
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool needs_look() const noexcept {
        return (word_ & (kKnown | kSide | kEmptyBits)) != kKnown;
    }
    // The emptiness of the fullest block so far.
    [[nodiscard]] CRUCIBLE_INLINE constexpr std::uint32_t emptiness() const noexcept { return word_ & kEmptyBits; }

    [[nodiscard]] constexpr std::uint32_t written_part(std::uint32_t count) const noexcept {
        std::uint32_t const empty = emptiness();
        if (empty == 0) return count;
        if (empty == 1) return count - count / 4;
        if (empty == kEmptiest) return 1;
        return ::foundation::core::max(count >> (empty - 1), std::uint32_t{1});
    }

    // Asks about one block.  The body tells for a place if the program wrote it.  Complexity: one question for an answer
    // that agrees, and at most five for another one.
    template <class IsWritten>
    [[nodiscard]] constexpr HabitAnswer ask(IsWritten&& is_written) const noexcept;

    friend constexpr bool operator==(BlockHabit, BlockHabit) noexcept = default;

private:
    // The emptiness, the first or the emptier answers in a row, a mark, and the mark of a known habit.  With empty blocks,
    // the mark tells that the last question was about the written part.  With full blocks there is one side only, and the mark
    // tells that the habit turned full.
    static constexpr std::uint32_t kEmptyBits = 7;
    static constexpr std::uint32_t kOneAnswer = 8;
    static constexpr std::uint32_t kSide = 64;
    static constexpr std::uint32_t kKnown = 128;
    // The answers until a young habit is settled.
    static constexpr std::uint32_t kOneYoung = 256;
    static constexpr std::uint32_t kYoungBits = 15 * kOneYoung;

    constexpr BlockHabit(std::uint32_t emptiness, std::uint32_t answers, std::uint32_t marks) noexcept
        : word_{::foundation::core::wrapping_narrow<std::uint16_t>(emptiness | answers * kOneAnswer | marks)} {}
    [[nodiscard]] constexpr std::uint32_t answers_() const noexcept { return word_ / kOneAnswer % (kMostAnswers + 1); }
    // The emptiness of the block.  The last place comes first, because most programs fill their blocks.  Then the search goes
    // by halves of the others.
    template <class IsWritten>
    [[nodiscard]] static constexpr std::uint32_t search_(IsWritten&& is_written) noexcept {
        if (::foundation::linear::call_lent(is_written, kEmptiest - 1)) return 0;
        std::uint32_t low = 0;
        for (std::uint32_t high = kEmptiest - 1; low < high;) {
            std::uint32_t const middle = (low + high) / 2;
            if (::foundation::linear::call_lent(is_written, middle))
                low = middle + 1;
            else
                high = middle;
        }
        return kEmptiest - low;
    }

    std::uint16_t word_ = 0;
};

struct HabitAnswer final {
    BlockHabit habit{};
    HabitChange change = HabitChange::learns;
};

template <class IsWritten>
constexpr HabitAnswer BlockHabit::ask(IsWritten&& is_written) const noexcept {
    std::uint32_t const empty = emptiness();
    std::uint32_t const answers = answers_();
    if (!is_known()) {
        std::uint32_t const seen = search_(is_written);
        std::uint32_t const fullest = answers == 0 ? seen : ::foundation::core::min(empty, seen);
        if (fullest == 0) return HabitAnswer{of_full_blocks(), HabitChange::fills};
        bool const is_last = answers + 1 == kFirstAnswers;
        std::uint32_t const marks = is_last ? kKnown | kYoungAnswers * kOneYoung : 0;
        return HabitAnswer{BlockHabit{fullest, is_last ? 0 : answers + 1, marks}, HabitChange::learns};
    }
    if (!is_settled()) {
        std::uint32_t const young = word_ / kOneYoung - 1;
        bool const is_fuller = ::foundation::linear::call_lent(is_written, kEmptiest - empty);
        std::uint32_t const seen = is_fuller ? search_(is_written) : empty;
        if (seen == 0) return HabitAnswer{of_full_blocks(), HabitChange::fills};
        return HabitAnswer{BlockHabit{seen, 0, kKnown | young * kOneYoung}, HabitChange::learns};
    }
    // The place behind the written part tells of a fuller block, and the last place of that part of an emptier one.  The two
    // take turns.  A full block has nothing behind it, and a row of emptier answers goes on with its own side.
    std::uint32_t const behind = kEmptiest - empty;
    bool const asks_below = behind == kEmptiest || answers != 0 || (behind != 0 && (word_ & kSide) == 0);
    if (!asks_below) {
        if (!::foundation::linear::call_lent(is_written, behind))
            return HabitAnswer{BlockHabit{empty, 0, kKnown}, HabitChange::agrees};
        std::uint32_t const seen = search_(is_written);
        return HabitAnswer{BlockHabit{seen, 0, kKnown | (seen == 0 ? kSide : 0)}, HabitChange::fuller};
    }
    std::uint32_t const marks = kKnown | (empty == 0 ? word_ & kSide : kSide);
    if (::foundation::linear::call_lent(is_written, behind - 1))
        return HabitAnswer{BlockHabit{empty, 0, marks}, HabitChange::agrees};
    if (answers + 1 < kMostAnswers) return HabitAnswer{BlockHabit{empty, answers + 1, marks}, HabitChange::doubts};
    return HabitAnswer{BlockHabit{search_(is_written), 0, kKnown | kSide}, HabitChange::emptier};
}

class QuestionWait final {
public:
    static constexpr std::uint32_t kMostWait = 191;
    static constexpr std::uint32_t kMostWaitOfFull = 4095;
    static constexpr std::uint32_t kCloseGives = 64;

    // A due question, whose word is zero.
    constexpr QuestionWait() noexcept = default;

    [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_running() const noexcept { return word_ % kOneWait != 0; }
    [[nodiscard]] constexpr bool is_close() const noexcept { return word_ % kSample >= kOneClose; }
    [[nodiscard]] constexpr bool is_due(BlockHabit habit) const noexcept {
        return !habit.is_settled() || (!is_running() && (!is_close() || !habit.fills_blocks()));
    }
    // A due question stays due, and the close gives end by their count.
    [[nodiscard]] CRUCIBLE_INLINE constexpr QuestionWait after_give() const noexcept {
        if (is_running()) [[likely]]
            return QuestionWait{word_ - 1};
        return QuestionWait{is_close() ? word_ - kOneClose : word_};
    }
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool has_sample() const noexcept { return word_ >= kSample; }
    // The gives of a settled habit wait for the answer.  A program that takes no block for the longest wait keeps another one
    // then.  The close gives and the ones of an unsettled habit keep each block, and the last one counts.
    [[nodiscard]] constexpr QuestionWait after_sample(BlockHabit habit) const noexcept {
        if (is_close() || !habit.is_settled()) return QuestionWait{word_ | kSample};
        return QuestionWait{make_(kMostWaitOfFull, word_ / kOneWait % kOneWait, 0).word_ | kSample};
    }
    [[nodiscard]] constexpr QuestionWait after_loss() const noexcept {
        return QuestionWait{word_ % kSample / kOneWait * kOneWait};
    }
    [[nodiscard]] constexpr QuestionWait after_answer(HabitChange change, std::uint32_t most) const noexcept {
        std::uint32_t const wait = word_ / kOneWait % kOneWait;
        if (change == HabitChange::learns) return QuestionWait{word_ % kSample};
        if (change == HabitChange::fuller) return make_(0, wait, kCloseGives);
        if (is_close()) return QuestionWait{word_ % kSample};
        if (change == HabitChange::fills) return make_(kMostWait, kMostWait, 0);
        // The wait of a row of emptier blocks is short, and the one of the habit goes on behind it.
        if (change == HabitChange::doubts) return make_(kWaitOfRow, wait, 0);
        std::uint32_t const before = change == HabitChange::emptier ? 0 : wait;
        std::uint32_t const longer = ::foundation::core::min(most, 2 * before + kFirstWait);
        return make_(longer, longer, 0);
    }

    friend constexpr bool operator==(QuestionWait, QuestionWait) noexcept = default;

private:
    // The gives until the next question, the wait of the last answer that agreed, the close gives, and the mark of a kept
    // block.
    static constexpr std::uint32_t kOneWait = 4096;
    static constexpr std::uint32_t kOneClose = kOneWait * kOneWait;
    static constexpr std::uint32_t kSample = std::uint32_t{1} << 31;
    static constexpr std::uint32_t kFirstWait = 7;
    static constexpr std::uint32_t kWaitOfRow = 3;

    constexpr explicit QuestionWait(std::uint32_t word) noexcept : word_{word} {}
    [[nodiscard]] static constexpr QuestionWait make_(std::uint32_t left, std::uint32_t wait,
                                                      std::uint32_t close) noexcept {
        return QuestionWait{left + wait * kOneWait + close * kOneClose};
    }

    std::uint32_t word_ = 0;
};

}  // namespace foundation::alloc
