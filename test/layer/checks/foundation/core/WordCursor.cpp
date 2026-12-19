// The compile-time checks of foundation/core/WordCursor.h.

#include <foundation/core/WordCursor.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core::detail::word_cursor_self_test {

// A cursor is a borrow of a text of the size of a TextView, and a text
// becomes a cursor only by its explicit constructor.  The seal of its
// TextView makes the cursor not trivially copyable, so std::bit_cast builds
// no cursor, as it builds no view.
static_assert(sizeof(WordCursor) == sizeof(TextView));
static_assert(!std::is_trivially_copyable_v<WordCursor>);
static_assert(std::is_trivially_copy_constructible_v<WordCursor> && std::is_trivially_destructible_v<WordCursor>);
static_assert(std::is_nothrow_default_constructible_v<WordCursor>);
static_assert(std::is_nothrow_constructible_v<WordCursor, TextView> && !std::is_convertible_v<TextView, WordCursor>);

// A blank is a space or a tab, and no other character.
static_assert(is_blank(' ') && is_blank('\t'));
static_assert(!is_blank('\n') && !is_blank('\r') && !is_blank('a') && !is_blank('\0'));

// The count of the words of a text.
[[nodiscard]] consteval std::size_t count_words(TextView text) {
    WordCursor words{text};
    std::size_t count = 0;
    while (words.next().is_some())
        ++count;
    return count;
}
static_assert(count_words(TextView{"  cpu3 12\t\t 0  Local timer"}) == 5);
static_assert(count_words(TextView{"word"}) == 1);
static_assert(count_words(TextView{" \t "}) == 0);
static_assert(count_words(TextView{}) == 0);

// The word at a position of a text, from 0, and the rest after it.
[[nodiscard]] consteval bool has_word_at(TextView text, std::size_t position, TextView expected) {
    WordCursor words{text};
    for (std::size_t skipped = 0; skipped < position; ++skipped) {
        if (words.next().is_none()) return false;
    }
    return words.next().is_some_and([expected](TextView word) { return word == expected; });
}
[[nodiscard]] consteval bool has_rest_after(TextView text, std::size_t taken, TextView expected) {
    WordCursor words{text};
    for (std::size_t index = 0; index < taken; ++index) {
        if (words.next().is_none()) return false;
    }
    return words.rest() == expected;
}
static_assert(has_word_at(TextView{"  cpu3 12\t\t 0"}, 0, TextView{"cpu3"}));
static_assert(has_word_at(TextView{"  cpu3 12\t\t 0"}, 2, TextView{"0"}));
static_assert(!has_word_at(TextView{"  cpu3 12\t\t 0"}, 3, TextView{}));
static_assert(has_rest_after(TextView{"LOC: 7 9  Local timer interrupts"}, 3, TextView{"  Local timer interrupts"}));
static_assert(has_rest_after(TextView{"a b"}, 2, TextView{}));

// Each call after the last word gives none, and the rest stays empty.
[[nodiscard]] consteval bool gives_none_after_the_end() {
    WordCursor words{TextView{"one "}};
    if (words.next().is_none()) return false;
    return words.next().is_none() && words.next().is_none() && words.rest().size() == 0;
}
static_assert(gives_none_after_the_end());

}  // namespace foundation::core::detail::word_cursor_self_test
