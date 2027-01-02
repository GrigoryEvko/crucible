#pragma once

// The habit of a program for its large blocks: which part of a block it writes, from the start of the block on.
//
//   BlockHabit                  the habit for the blocks of one power of two of the size
//     habit.fills_blocks()      true when the program writes more than three quarters of a block, and before the first answer
//     habit.written_part(count) the granules of a block of the count that the program writes, at most
//     BlockHabit::of_full_blocks()
//                               the known habit of a program that fills its blocks
//     habit.has_no_answer()     true before the first answer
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
//     wait.after_mark()         the wait whose next take looks for such a block, also when no give kept one
//     wait.has_sample()         true until the answer about that block
//     wait.after_loss()         the wait when nobody can ask about that block any more
//     wait.after_give()         the wait with one give fewer
//     wait.after_answer(habit, change, most)
//                               the wait that the answer about a block with the habit sets, which is not longer than most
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
//   young for kYoungAnswers more answers, which only look for a fuller block.
//   A fuller block changes each habit at once, and an emptier one only does with kMostAnswers such answers in a row.
//   The two errors have different costs.  A program that fills its blocks and gets slots (foundation/alloc/LargeSpace.h)
//   can hold two times the memory.  One that leaves its blocks empty and gets exact places takes page faults.
//
// Waits
//   A question is a call of the kernel, and it takes as long as some ten takes.  With cold caches it takes ten times longer.
//   So the wait between two of them counts the gives of the space, for all sizes together.  With empty blocks it is
//   kMostWait, so one step in two hundred asks.  With full blocks, each answer that agrees makes it longer, up to
//   kMostWaitOfFull, because the exact places stay good for such a program also when its blocks get emptier: they have
//   frames then.
//   The first answer of each size comes at once, because without it an empty block gets an exact place.  Then the sizes that
//   learn share kEarlyQuestions questions with no wait, and the later ones wait as the others do.  So a short program has
//   few questions too, and its p99 is the time of a step with none.
//   No size takes the answer of another one.  Many programs fill their first large block, such as a file that they read, and
//   write only a part of the later ones.  With a shared answer, these blocks would get exact places for some hundred gives,
//   and the program would hold some times its memory.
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
    [[nodiscard]] constexpr bool has_no_answer() const noexcept { return word_ == 0; }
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
    // The blocks of the time before stand in slots, so their gives need a look.
    [[nodiscard]] static constexpr BlockHabit turned_full_() noexcept { return BlockHabit{0, 0, kKnown | kSide}; }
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
        if (fullest == 0 && answers == 0) return HabitAnswer{of_full_blocks(), HabitChange::fills};
        if (fullest == 0) return HabitAnswer{turned_full_(), HabitChange::fuller};
        bool const is_last = answers + 1 == kFirstAnswers;
        std::uint32_t const marks = is_last ? kKnown | kYoungAnswers * kOneYoung : 0;
        return HabitAnswer{BlockHabit{fullest, is_last ? 0 : answers + 1, marks}, HabitChange::learns};
    }
    if (!is_settled()) {
        std::uint32_t const young = word_ / kOneYoung - 1;
        bool const is_fuller = ::foundation::linear::call_lent(is_written, kEmptiest - empty);
        std::uint32_t const seen = is_fuller ? search_(is_written) : empty;
        if (seen == 0) return HabitAnswer{turned_full_(), HabitChange::fuller};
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
        return HabitAnswer{seen == 0 ? turned_full_() : BlockHabit{seen, 0, kKnown}, HabitChange::fuller};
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
    static constexpr std::uint32_t kEarlyQuestions = 16;

    // A due question, whose word is zero.
    constexpr QuestionWait() noexcept = default;

    [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_running() const noexcept { return word_ % kOneWait != 0; }
    [[nodiscard]] constexpr bool is_close() const noexcept { return parts_().close != 0; }
    [[nodiscard]] constexpr bool is_due(BlockHabit habit) const noexcept {
        if (!habit.is_settled()) return habit.has_no_answer() || parts_().early < kEarlyQuestions || !is_running();
        return !is_running() && (!is_close() || !habit.fills_blocks());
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
        Parts parts = parts_();
        if (parts.close == 0 && habit.is_settled()) parts.left = kMostWaitOfFull;
        return QuestionWait{make_(parts).word_ | kSample};
    }
    [[nodiscard]] constexpr QuestionWait after_mark() const noexcept { return QuestionWait{word_ | kSample}; }
    [[nodiscard]] constexpr QuestionWait after_loss() const noexcept {
        Parts parts = parts_();
        parts.left = 0;
        return make_(parts);
    }
    // The answer was about a block with the habit.
    [[nodiscard]] constexpr QuestionWait after_answer(BlockHabit habit, HabitChange change,
                                                      std::uint32_t most) const noexcept {
        Parts parts = parts_();
        if (!habit.is_settled()) parts.early = ::foundation::core::min(parts.early + 1, kEarlyQuestions);
        if (change == HabitChange::fuller) return make_(Parts{0, parts.wait, kCloseGives, 0});
        if (change == HabitChange::learns) {
            if (parts.left == 0) parts.left = kMostWait;
            return make_(parts);
        }
        if (parts.close != 0) return make_(parts);
        // The wait of a row of emptier blocks is short, and the one of the habit goes on behind it.
        if (change == HabitChange::doubts) {
            parts.left = kWaitOfRow;
            return make_(parts);
        }
        bool const is_new = change == HabitChange::fills || change == HabitChange::emptier;
        parts.wait = is_new ? kMostWait : ::foundation::core::min(most, 2 * parts.wait + kMostWait);
        parts.left = parts.wait;
        return make_(parts);
    }

    friend constexpr bool operator==(QuestionWait, QuestionWait) noexcept = default;

private:
    // The gives until the next question, the wait of the last answer that agreed, the close gives, and the early questions
    // that were asked.
    struct Parts final {
        std::uint32_t left = 0;
        std::uint32_t wait = 0;
        std::uint32_t close = 0;
        std::uint32_t early = 0;
    };
    static constexpr std::uint64_t kOneWait = 4096;
    static constexpr std::uint64_t kOneClose = kOneWait * kOneWait;
    static constexpr std::uint64_t kOneEarly = kOneClose * 256;
    // The mark of a kept block.
    static constexpr std::uint64_t kSample = std::uint64_t{1} << 63;
    static constexpr std::uint32_t kWaitOfRow = 3;

    constexpr explicit QuestionWait(std::uint64_t word) noexcept : word_{word} {}
    [[nodiscard]] constexpr Parts parts_() const noexcept {
        auto const part = [this](std::uint64_t one, std::uint64_t count) noexcept {
            return ::foundation::core::wrapping_narrow<std::uint32_t>(word_ / one % count);
        };
        return Parts{part(1, kOneWait), part(kOneWait, kOneWait), part(kOneClose, 256), part(kOneEarly, 256)};
    }
    [[nodiscard]] static constexpr QuestionWait make_(Parts parts) noexcept {
        return QuestionWait{parts.left + parts.wait * kOneWait + parts.close * kOneClose + parts.early * kOneEarly};
    }

    std::uint64_t word_ = 0;
};

}  // namespace foundation::alloc
