#pragma once

// The habit of a program for its large blocks: which part of a block it writes, from the start of the block on.
//
//   BlockHabit                  the habit for the blocks of one power of two of the size
//     habit.fills_blocks()      true when the program writes more than three quarters of a block, and for an unknown habit
//     habit.written_part(count) the granules of a block of the count that the program writes, at most
//     habit.is_known()          true after the first answers
//     habit.is_question_due()   true when the next given block is one to ask about
//     habit.after_give()        the habit with one give fewer until the next question
//     habit.with_question_due() the habit with the next question at the next give
//     habit.ask(is_written)     the habit after a question about one block (HabitAnswer)
//   granule_of_place(place, count)
//                               the granule of a block that a question at the place is about
//
// Places
//   A question is about one page: did the program write it?  The places of a block stand behind its first granule, and a
//   little behind a sixteenth, an eighth, a quarter, a half and three quarters of it.  Programs write round parts such as a
//   half, so a place stands an eighth of its part behind that part.  Some written places in a row and then the others with
//   no write give the emptiness of a block, from 0 for a full one up to kEmptiest for one granule.
//
// Learning
//   The first kFirstAnswers blocks give the habit, and the fullest one of them counts.  A full one ends these questions.
//   After that, a fuller block changes the habit at once, and an emptier one only does with kMostAnswers such answers in a
//   row.  The two errors have different costs.  A program that fills its blocks and gets slots (foundation/alloc/LargeSpace.h)
//   can hold two times the memory.  One that leaves its blocks empty and gets exact places takes page faults.
//
// Waits
//   A question is a call of the kernel, and it takes as long as some ten takes.  So the wait between two of them counts
//   gives, and each answer that agrees doubles it.  With empty blocks it ends at kMostWait, so fewer than one give in a
//   hundred asks.  With full blocks it ends at kMostWaitOfFull, because the exact places stay good for such a program also
//   when its blocks get emptier: they have frames then.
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

class BlockHabit;

// The habit after a question.  is_fuller is true when the block was fuller than the habit before.
struct HabitAnswer;

class BlockHabit final {
public:
    static constexpr std::uint32_t kFirstAnswers = 4;
    static constexpr std::uint32_t kMostAnswers = 7;
    static constexpr std::uint32_t kMostWait = 127;
    static constexpr std::uint32_t kMostWaitOfFull = 4095;

    // An unknown habit, whose word is zero.
    constexpr BlockHabit() noexcept = default;

    [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_known() const noexcept { return (word_ & kKnown) != 0; }
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool fills_blocks() const noexcept { return emptiness() == 0; }
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_question_due() const noexcept { return (word_ & kLeftBits) == 0; }
    [[nodiscard]] CRUCIBLE_INLINE constexpr std::uint32_t emptiness() const noexcept { return word_ & kEmptyBits; }

    [[nodiscard]] constexpr std::uint32_t written_part(std::uint32_t count) const noexcept {
        std::uint32_t const empty = emptiness();
        if (empty == 0) return count;
        if (empty == 1) return count - count / 4;
        if (empty == kEmptiest) return 1;
        return ::foundation::core::max(count >> (empty - 1), std::uint32_t{1});
    }

    // A due question stays due.
    [[nodiscard]] CRUCIBLE_INLINE constexpr BlockHabit after_give() const noexcept {
        return is_question_due() ? *this : BlockHabit{word_ - kOneLeft};
    }
    [[nodiscard]] constexpr BlockHabit with_question_due() const noexcept { return BlockHabit{word_ & ~kLeftBits}; }

    // Asks about one block.  The body tells for a place if the program wrote it.  Complexity: one question for an answer
    // that agrees, and at most four for another one.
    template <class IsWritten>
    [[nodiscard]] constexpr HabitAnswer ask(IsWritten&& is_written) const noexcept;

    friend constexpr bool operator==(BlockHabit, BlockHabit) noexcept = default;

private:
    // The emptiness, the emptier answers in a row, the side of the last question, the mark of a known habit, the gives until
    // the next question, and the last wait.
    static constexpr std::uint32_t kEmptyBits = 7;
    static constexpr std::uint32_t kOneAnswer = 8;
    static constexpr std::uint32_t kAskedBelow = 64;
    static constexpr std::uint32_t kKnown = 128;
    static constexpr std::uint32_t kOneLeft = 256;
    static constexpr std::uint32_t kLeftBits = 4095 * kOneLeft;
    static constexpr std::uint32_t kOneWait = 4096 * kOneLeft;
    // The waits after a change, and inside of a row of emptier answers.
    static constexpr std::uint32_t kFirstWait = 7;
    static constexpr std::uint32_t kWaitOfRow = 3;

    constexpr explicit BlockHabit(std::uint32_t word) noexcept : word_{word} {}
    [[nodiscard]] static constexpr BlockHabit make_(std::uint32_t emptiness, std::uint32_t answers, std::uint32_t marks,
                                                    std::uint32_t wait) noexcept {
        return BlockHabit{emptiness | answers * kOneAnswer | marks | wait * kOneLeft | wait * kOneWait};
    }
    [[nodiscard]] constexpr std::uint32_t answers_() const noexcept { return word_ / kOneAnswer % (kMostAnswers + 1); }
    [[nodiscard]] constexpr std::uint32_t longer_wait_() const noexcept {
        return ::foundation::core::min(fills_blocks() ? kMostWaitOfFull : kMostWait,
                                       2 * (word_ / kOneWait) + kFirstWait);
    }
    // The emptiness of the block, by halves of the places.
    template <class IsWritten>
    [[nodiscard]] static constexpr std::uint32_t search_(IsWritten&& is_written) noexcept {
        std::uint32_t low = 0;
        for (std::uint32_t high = kEmptiest; low < high;) {
            std::uint32_t const middle = (low + high) / 2;
            if (::foundation::linear::call_lent(is_written, middle))
                low = middle + 1;
            else
                high = middle;
        }
        return kEmptiest - low;
    }

    std::uint32_t word_ = 0;
};

struct HabitAnswer final {
    BlockHabit habit{};
    bool is_fuller = false;
};

template <class IsWritten>
constexpr HabitAnswer BlockHabit::ask(IsWritten&& is_written) const noexcept {
    std::uint32_t const empty = emptiness();
    std::uint32_t const answers = answers_();
    if (!is_known()) {
        std::uint32_t const seen = search_(is_written);
        std::uint32_t const fullest = answers == 0 ? seen : ::foundation::core::min(empty, seen);
        if (fullest == 0) return HabitAnswer{make_(0, 0, kKnown, kMostWait)};
        bool const is_last = answers + 1 == kFirstAnswers;
        return HabitAnswer{make_(fullest, is_last ? 0 : answers + 1, is_last ? kKnown : 0, 0)};
    }
    // The place behind the written part tells of a fuller block, and the last place of that part of an emptier one.  The two
    // take turns.  A full block has nothing behind it, and a row of emptier answers goes on with its own side.
    std::uint32_t const behind = kEmptiest - empty;
    bool const asks_below = behind == kEmptiest || answers != 0 || (behind != 0 && (word_ & kAskedBelow) == 0);
    std::uint32_t const marks = kKnown | (asks_below ? kAskedBelow : 0);
    if (!asks_below) {
        if (!::foundation::linear::call_lent(is_written, behind))
            return HabitAnswer{make_(empty, 0, marks, longer_wait_())};
        return HabitAnswer{make_(search_(is_written), 0, marks, kFirstWait), true};
    }
    if (::foundation::linear::call_lent(is_written, behind - 1))
        return HabitAnswer{make_(empty, 0, marks, longer_wait_())};
    if (answers + 1 < kMostAnswers) return HabitAnswer{make_(empty, answers + 1, marks, kWaitOfRow)};
    return HabitAnswer{make_(search_(is_written), 0, marks, kFirstWait)};
}

}  // namespace foundation::alloc
