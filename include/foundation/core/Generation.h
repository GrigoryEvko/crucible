#pragma once

// The generation of a slot: the count of the starts and the ends of the
// values of one slot of a table whose keys outlive their values.
//
//   SlotGeneration<Word>  the generation of a slot in each state: free, live
//                         or retired.  A table holds one for each slot
//   FreeGeneration<Word>  the generation of a slot that can take a value
//   LiveGeneration<Word>  the generation of a slot that holds a value, and
//                         of each key and each handle of that value
//
// The word
//   Word is an unsigned word of 8, 16 or 32 bits.  A slot that no value took
//   has the word zero.  The start of a value adds one, and the end of a value
//   adds one.  So an even word is free and an odd word is live, and the
//   generation of a value differs from each earlier and each later generation
//   of its slot.  A key of an ended value never matches its slot again.
//
// Retired generation
//   A wrap of the word would give the generations of the first values again,
//   and an old key would match a new value.  So the largest even word is the
//   retired generation.  The end of the largest live generation gives it, and
//   it has no start, so a retired slot takes no value again.  The state is in
//   the word: is_retired() reads nothing but the word, and a holder keeps no
//   second record.  A slot takes 2^(bits - 1) - 1 values: 127 for a word of 8
//   bits.  No generation has the largest word, so a holder can use that word
//   in the empty value of a key.
//
// Doors
//   FreeGeneration{}             the generation of a slot that no value took
//   free.started()               the live generation of the next value.  Each
//                                free generation has one, so the start tests
//                                nothing
//   live.ended()                 the generation of the slot after the end of
//                                the value: free, or retired
//   live.freed()                 the free generation after the end of the
//                                value, or no value when the end retires the
//                                slot
//   free.state(), live.state()   the generation as the state of its slot
//   state.is_live(), state.is_retired(), state.is_free()
//   state.raw(), live.raw(), free.raw()
//                                the word, for a key, a handle and an atomic
//                                cell
//
// Own data and outside data
//   A holder that reads the generation of its own slot through an invariant
//   takes it with no check: free_of_own_slot() for a slot that its stack of
//   free slots names, and live_of_own_slot() for a slot whose value it holds.
//   SlotGeneration::of_own_word(word) gives the generation of a word that the
//   holder stored from raw(), such as the word of an atomic cell.  These
//   three doors test nothing, and the holder states its invariant at the
//   call.
//   A generation that can be in each state, and a word from outside the
//   program, go through a check door: state.try_free(), state.try_live() and
//   LiveGeneration::check(word).  Each one gives no value in place of a
//   generation that the word does not hold.
//   Each of the three types holds a byte seal (foundation/ByteSeal.h).  So
//   no bit cast builds a generation from bytes, and each generation comes
//   from a door that names its claim.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Number.h>

#include <concepts>
#include <cstdint>

namespace foundation::core {

// The word of a generation.  A word of 64 bits is refused: a key holds the
// index of its slot and its generation in one word of 64 bits.
template <class Word>
concept GenerationWord =
    std::same_as<Word, std::uint8_t> || std::same_as<Word, std::uint16_t> || std::same_as<Word, std::uint32_t>;

// The word of the retired generation: the largest even word.
template <GenerationWord Word>
inline constexpr Word retired_generation_word = static_cast<Word>(max_of<Word> - 1U);

template <GenerationWord Word>
class FreeGeneration;
template <GenerationWord Word>
class LiveGeneration;

// The generation of a slot in each state.  The invariant: the word is below
// the largest word.
template <GenerationWord Word>
class SlotGeneration final {
    Word word_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    friend class FreeGeneration<Word>;
    friend class LiveGeneration<Word>;

    constexpr explicit SlotGeneration(Word word) noexcept : word_{word} {}

public:
    // The generation of a slot that no value took: free.
    constexpr SlotGeneration() noexcept = default;

    // The generation of a word of own data: the holder stored the word from
    // raw() of a generation.  No test.
    [[nodiscard]] static constexpr SlotGeneration of_own_word(Word word) noexcept { return SlotGeneration{word}; }

    [[nodiscard]] constexpr Word raw() const noexcept { return word_; }

    // True when the slot holds a value: the word is odd.
    [[nodiscard]] constexpr bool is_live() const noexcept { return (word_ & 1U) != 0; }

    // True when the slot takes no value again: the word is the largest even
    // word.
    [[nodiscard]] constexpr bool is_retired() const noexcept { return word_ == retired_generation_word<Word>; }

    // True when the slot can take a value.
    [[nodiscard]] constexpr bool is_free() const noexcept { return !is_live() && !is_retired(); }

    // The free generation of the slot, or no value for a live and for a
    // retired slot.  The check door of a slot that can be in each state.
    [[nodiscard]] constexpr Option<FreeGeneration<Word>> try_free() const noexcept {
        if (!is_free()) {
            return none;
        }
        return Option<FreeGeneration<Word>>::some(FreeGeneration<Word>{word_});
    }

    // The live generation of the slot, or no value for a free and for a
    // retired slot.  The check door of a slot that can be in each state.
    [[nodiscard]] constexpr Option<LiveGeneration<Word>> try_live() const noexcept {
        if (!is_live()) {
            return none;
        }
        return Option<LiveGeneration<Word>>::some(LiveGeneration<Word>{word_});
    }

    // The free generation of a slot of own data: an invariant of the holder
    // proves that the slot is free.  No test.
    [[nodiscard]] constexpr FreeGeneration<Word> free_of_own_slot() const noexcept {
        return FreeGeneration<Word>{word_};
    }

    // The live generation of a slot of own data: an invariant of the holder
    // proves that the slot holds a value.  No test.
    [[nodiscard]] constexpr LiveGeneration<Word> live_of_own_slot() const noexcept {
        return LiveGeneration<Word>{word_};
    }

    [[nodiscard]] constexpr bool operator==(SlotGeneration const& other) const noexcept { return word_ == other.word_; }
};

// The generation of a slot that can take a value.  The invariant: the word is
// even and below the retired word.  So the start adds one with no wrap, and
// it gives an odd word below the largest word.
template <GenerationWord Word>
class FreeGeneration final {
    Word word_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    friend class SlotGeneration<Word>;
    friend class LiveGeneration<Word>;

    constexpr explicit FreeGeneration(Word word) noexcept : word_{word} {}

public:
    // The generation of a slot that no value took.
    constexpr FreeGeneration() noexcept = default;

    [[nodiscard]] constexpr Word raw() const noexcept { return word_; }

    // The generation as the state of its slot.
    [[nodiscard]] constexpr SlotGeneration<Word> state() const noexcept { return SlotGeneration<Word>{word_}; }

    // The live generation of the next value of the slot: one more.  Each
    // free generation has one, so the door tests nothing.
    [[nodiscard]] constexpr LiveGeneration<Word> started() const noexcept {
        return LiveGeneration<Word>{static_cast<Word>(word_ + 1U)};
    }

    [[nodiscard]] constexpr bool operator==(FreeGeneration const& other) const noexcept { return word_ == other.word_; }
};

// The generation of a slot that holds a value.  A key and a handle of the
// value hold its word.  The invariant: the word is odd and below the largest
// word.  It has no default value: only the start of a free generation and a
// check door give one, and the door for own data of a holder.
template <GenerationWord Word>
class LiveGeneration final {
    Word word_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    friend class SlotGeneration<Word>;
    friend class FreeGeneration<Word>;

    constexpr explicit LiveGeneration(Word word) noexcept : word_{word} {}

public:
    // The live generation of a word from outside the program, or no value for
    // a word that no live generation has: an even word, the largest word, and
    // a word that the Word does not hold.  The test of the low bit comes
    // first, so a holder that compares the generation with its slot after it
    // loads the slot only for an odd word.  The result is an
    // Option<LiveGeneration>.  The return type is deduced, so the Option is
    // named only where this class is complete.
    template <UnsignedInteger Claim>
    [[nodiscard]] static constexpr auto check(Claim claimed) noexcept {
        using Result = Option<LiveGeneration>;
        std::uint64_t const wide = claimed;
        if ((wide & 1U) == 0) {
            return Result{none};
        }
        if (wide >= std::uint64_t{max_of<Word>}) {
            return Result{none};
        }
        return Result::some(LiveGeneration{static_cast<Word>(wide)});
    }

    [[nodiscard]] constexpr Word raw() const noexcept { return word_; }

    // The generation as the state of its slot.
    [[nodiscard]] constexpr SlotGeneration<Word> state() const noexcept { return SlotGeneration<Word>{word_}; }

    // The generation of the slot after the end of the value: one more.  It
    // is free, or it is retired after the largest live generation.
    [[nodiscard]] constexpr SlotGeneration<Word> ended() const noexcept {
        return SlotGeneration<Word>{static_cast<Word>(word_ + 1U)};
    }

    // The free generation after the end of the value, or no value when the
    // end retires the slot.  One compare.
    [[nodiscard]] constexpr Option<FreeGeneration<Word>> freed() const noexcept {
        if (word_ == static_cast<Word>(retired_generation_word<Word> - 1U)) {
            return none;
        }
        return Option<FreeGeneration<Word>>::some(FreeGeneration<Word>{static_cast<Word>(word_ + 1U)});
    }

    [[nodiscard]] constexpr bool operator==(LiveGeneration const& other) const noexcept { return word_ == other.word_; }
};

}  // namespace foundation::core
