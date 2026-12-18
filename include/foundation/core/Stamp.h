#pragma once

// A point on a clock of one domain that only moves forward, such as the time
// of the monotonic clock in nanoseconds or the tick of a heap.
//
//   Stamp<Tag, Word>
//     One unsigned Word.  The Tag names the clock, so a time in nanoseconds
//     and a tick of a heap are two types, and no stamp of one clock meets a
//     stamp of the other.  A clock of the domain never passes the top of the
//     Word, so the order of two stamps is the order of their words.
//
// Doors
//   Stamp<Tag, Word>{word}     the stamp of a word that the clock gave.  Each
//                              word is a stamp, so the door checks nothing,
//                              and the constructor is explicit
//   Stamp<Tag, Word>{}         the stamp zero, the start of the clock
//
// Reads
//   word()                     the word
//   advanced(steps)            the stamp steps later.  The clock never passes
//                              the top of the word: a fatal invariant
//   steps_since(earlier)       the steps from earlier to this stamp, or no
//                              value when earlier is later than this stamp,
//                              such as a stamp of a clock that a test stepped
//                              back
//   ==, <, <=, >, >=           the order of the words

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Number.h>

#include <type_traits>

namespace foundation::core {

// The clock and the word of a stamp: a class tag, and an unsigned integer
// that is not bool.
template <class Tag, class Word>
concept StampDomain = std::is_class_v<Tag> && UnsignedInteger<Word> && !std::is_same_v<Word, bool>;

template <class Tag, class Word>
    requires StampDomain<Tag, Word>
class Stamp final {
    Word word_{};

public:
    using tag_type = Tag;
    using word_type = Word;

    // The stamp zero, the start of the clock.
    constexpr Stamp() noexcept = default;

    // The stamp of a word that the clock gave.
    constexpr explicit Stamp(Word word) noexcept : word_{word} {}

    [[nodiscard]] constexpr Word word() const noexcept { return word_; }

    // The stamp steps later.  A Word narrower than int promotes, and the
    // check keeps the sum inside the Word.  The cold bodies of the static
    // library foundation call it from noexcept code, so the check is a fatal
    // invariant in each build, which adds no call of std::terminate.
    [[nodiscard]] constexpr Stamp advanced(Word steps) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(steps <= ::foundation::core::wrapping_narrow<Word>(max_of<Word> - word_));
        return Stamp{::foundation::core::wrapping_narrow<Word>(word_ + steps)};
    }

    // The steps from earlier to this stamp, or no value when earlier is
    // later.  Complexity: one compare.
    [[nodiscard]] constexpr Option<Word> steps_since(Stamp earlier) const noexcept {
        if (earlier.word_ > word_) return none;
        return Option<Word>::some(::foundation::core::wrapping_narrow<Word>(word_ - earlier.word_));
    }

    [[nodiscard]] friend constexpr bool operator==(Stamp left, Stamp right) noexcept {
        return left.word_ == right.word_;
    }
    [[nodiscard]] friend constexpr bool operator<(Stamp left, Stamp right) noexcept { return left.word_ < right.word_; }
    [[nodiscard]] friend constexpr bool operator<=(Stamp left, Stamp right) noexcept {
        return left.word_ <= right.word_;
    }
    [[nodiscard]] friend constexpr bool operator>(Stamp left, Stamp right) noexcept { return left.word_ > right.word_; }
    [[nodiscard]] friend constexpr bool operator>=(Stamp left, Stamp right) noexcept {
        return left.word_ >= right.word_;
    }
};

}  // namespace foundation::core
