#pragma once

// The words of a text, for a reader of the lines of a file of the kernel.
//
//   is_blank(character)        a space or a tab, the separator of two words
//   WordCursor(text)           the words of a text in their order, each run
//                              of characters with no blank
//
// The header stands apart from foundation/core/Algorithms.h, which most units
// include.  Only a reader of words includes it, so no other unit compiles the
// cursor and its Option of a TextView.

#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>

#include <cstddef>

namespace foundation::core {

// True for a blank, the separator of the words of a WordCursor: a space or a
// tab.
[[nodiscard]] constexpr bool is_blank(char character) noexcept { return character == ' ' || character == '\t'; }

// The words of a text in their order: each run of characters with no blank.
// The cursor borrows the text, as a TextView does.  next() gives the next
// word, or none after the last word, and each later call gives none.  rest()
// gives the text after the last word that next() gave, with its blanks, so a
// caller reads the tail of a line after some words.  Complexity: each call of
// next() reads the blanks before its word and the characters of the word.
class WordCursor final {
    TextView rest_{};

public:
    constexpr WordCursor() noexcept = default;
    explicit constexpr WordCursor(TextView text) noexcept : rest_{text} {}

    // The next word, or none when the rest holds only blanks.
    [[nodiscard]] constexpr Option<TextView> next() noexcept {
        std::size_t blanks = 0;
        for (char const character : rest_) {
            if (!is_blank(character)) break;
            ++blanks;
        }
        TextView const from = rest_.suffix_after(blanks);
        std::size_t length = 0;
        for (char const character : from) {
            if (is_blank(character)) break;
            ++length;
        }
        rest_ = from.suffix_after(length);
        if (length == 0) return Option<TextView>{};
        return Option<TextView>::some(from.prefix_up_to(length));
    }

    // The text after the last word that next() gave.
    [[nodiscard]] constexpr TextView rest() const noexcept { return rest_; }
};

}  // namespace foundation::core
