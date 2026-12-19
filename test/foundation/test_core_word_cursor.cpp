// The words of a text of foundation/core/WordCursor.h at run time: the cursor
// gives each run of characters with no blank in order, keeps the tail after a
// word, and gives none after the last word.  The check file of the header
// holds the same cases in a constant evaluation.

#include <foundation/core/WordCursor.h>

#include <foundation/Platform.h>

namespace {

namespace core = ::foundation::core;

using core::TextView;
using core::WordCursor;

// True when the next word of the cursor is the expected text.
[[nodiscard]] bool next_word_is(WordCursor& words, TextView expected) noexcept {
    return words.next().is_some_and([expected](TextView word) noexcept { return word == expected; });
}

// The cursor skips each run of blanks, a space or a tab, and keeps the tail
// after the last word that it gave.  After the last word, each call gives
// none.
void test_each_word_comes_in_order() {
    WordCursor words{TextView{"  cpu3 12\t\t 0  Local timer"}};
    CRUCIBLE_FATAL_INVARIANT(next_word_is(words, TextView{"cpu3"}));
    CRUCIBLE_FATAL_INVARIANT(next_word_is(words, TextView{"12"}));
    CRUCIBLE_FATAL_INVARIANT(next_word_is(words, TextView{"0"}));
    CRUCIBLE_FATAL_INVARIANT(words.rest() == TextView{"  Local timer"});
    CRUCIBLE_FATAL_INVARIANT(next_word_is(words, TextView{"Local"}));
    CRUCIBLE_FATAL_INVARIANT(next_word_is(words, TextView{"timer"}));
    CRUCIBLE_FATAL_INVARIANT(words.next().is_none());
    CRUCIBLE_FATAL_INVARIANT(words.next().is_none());
}

// A text of blanks and an empty text hold no word.
void test_a_text_of_blanks_holds_no_word() {
    WordCursor blanks{TextView{" \t "}};
    CRUCIBLE_FATAL_INVARIANT(blanks.next().is_none());
    WordCursor empty{};
    CRUCIBLE_FATAL_INVARIANT(empty.next().is_none() && empty.rest().size() == 0);
}

// A blank is a space or a tab.  A newline is no blank, because a reader of
// lines gives each line with no newline.
void test_a_blank_is_a_space_or_a_tab() {
    CRUCIBLE_FATAL_INVARIANT(core::is_blank(' ') && core::is_blank('\t'));
    CRUCIBLE_FATAL_INVARIANT(!core::is_blank('\n') && !core::is_blank('a') && !core::is_blank('\0'));
}

}  // namespace

int main() {
    test_each_word_comes_in_order();
    test_a_text_of_blanks_holds_no_word();
    test_a_blank_is_a_space_or_a_tab();
    return 0;
}
