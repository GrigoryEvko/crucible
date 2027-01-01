#pragma once

// The search of the model checker: each execution is one list of choices, and
// the search goes through every list, depth first.
//
// choose(count) gives the next choice of an execution, a number below count.
// The first execution takes 0 each time.  advance() then moves to the next list:
// the last choice that is not at its end goes up by one, and the choices after
// it start again at 0.  An execution is a function of its choices, so a list of
// choices runs the same execution again.  No part of the search is random.
//
// A search that takes too long for one test splits into parts.  Each part takes one
// alternative of the first choice (SearchPart), so the parts together take each list that
// the whole search takes.  A part names the count of the alternatives.  A program whose
// first choice has a different count refuses the part, so no alternative is left out in
// silence.
//
// The text of a list has one character for each choice: the digits, the small
// letters and the capital letters stand for 0 to 61.  The zeros at the end say
// nothing, because 0 is the choice of a list that ended, so the text leaves them
// out.

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

// The most choices of one execution, and the most alternatives of one choice.
inline constexpr std::size_t kChoices = 4096;
inline constexpr std::uint32_t kAlternatives = 62;

using ChoiceText = ::fixy::FixedText<kChoices>;

// The lists of one search: each one, or those whose first choice is index.
struct SearchPart final {
    // The alternative of the first choice, below count.
    std::uint16_t index = 0;
    // The count of the alternatives of the first choice.  The count 0 is the whole search.
    std::uint16_t count = 0;

    [[nodiscard]] constexpr bool is_whole() const noexcept { return count == 0; }
};

class Search final {
public:
    constexpr explicit Search(SearchPart part) noexcept : part_{part} {
        CRUCIBLE_PRE(part.is_whole() || (part.index < part.count && part.count <= kAlternatives));
    }

    // Starts the next execution at the first choice.
    void restart() noexcept { depth_ = 0; }

    // The next choice of the execution, below count.  A count of 1 is no choice
    // and takes no place in the list.  No value when the execution has more than
    // kChoices choices, or when the choice has more than kAlternatives
    // alternatives.  Also no value at the first choice, when the part of the
    // search names a different count.
    [[nodiscard]] ::fixy::Option<std::uint32_t> choose(std::uint32_t count) noexcept {
        CRUCIBLE_PRE(count != 0);
        if (count == 1) return ::fixy::some(std::uint32_t{0});
        if (count > kAlternatives || depth_ == kChoices) return ::fixy::none;
        bool const is_first = depth_ == 0;
        if (is_first && !part_.is_whole() && count != part_.count) return ::fixy::none;
        Place const place = place_of_(depth_);
        ++depth_;
        if (depth_ > size_) {
            chosen_.set(place, ::fixy::saturating_narrow<std::uint8_t>(is_first ? part_.index : 0U));
            size_ = depth_;
        }
        counts_.set(place, ::fixy::saturating_narrow<std::uint8_t>(count));
        // A list from a text can name an alternative that the execution lacks.
        if (chosen_.at(place) >= count) return ::fixy::none;
        return ::fixy::some(std::uint32_t{chosen_.at(place)});
    }

    // Moves to the next list.  False when every list of the part ran.
    [[nodiscard]] bool advance() noexcept {
        std::size_t const kept = part_.is_whole() ? 0 : 1;
        size_ = depth_;
        while (size_ > kept) {
            Place const last = place_of_(size_ - 1);
            if (chosen_.at(last) + 1U < counts_.at(last)) {
                chosen_.set(last, ::fixy::saturating_narrow<std::uint8_t>(chosen_.at(last) + 1U));
                return true;
            }
            --size_;
        }
        return false;
    }

    // The text of the list of the execution that ran.
    [[nodiscard]] ChoiceText text() const noexcept {
        std::size_t end = depth_;
        while (end != 0 && chosen_.at(place_of_(end - 1)) == 0)
            --end;
        ChoiceText text{};
        for (std::size_t place = 0; place < end; ++place)
            text.append(letter_of_(chosen_.at(place_of_(place)))).expect("the text has room for each choice");
        return text;
    }

    // Takes the list of text for the next execution.  False for a character that
    // stands for no choice, and for a text of more than kChoices characters.
    [[nodiscard]] bool take(::fixy::TextView text) noexcept {
        if (text.size() > kChoices) return false;
        size_ = 0;
        for (char const letter : text) {
            CRUCIBLE_LET_ELSE(choice, choice_of_(letter), false);
            chosen_.set(place_of_(size_), choice);
            ++size_;
        }
        depth_ = 0;
        return true;
    }

private:
    using Place = ::fixy::Index<kChoices>;

    [[nodiscard]] static Place place_of_(std::size_t raw) noexcept {
        return Place::check(raw).expect("the list has at most kChoices choices");
    }
    [[nodiscard]] static char letter_of_(std::uint32_t choice) noexcept {
        constexpr ::fixy::TextView kLetters{"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"};
        for (char const letter : kLetters) {
            if (choice == 0) return letter;
            --choice;
        }
        ::fixy::fatal("a choice is below kAlternatives");
    }
    [[nodiscard]] static ::fixy::Option<std::uint8_t> choice_of_(char letter) noexcept {
        for (std::uint8_t choice = 0; choice < kAlternatives; ++choice)
            if (letter_of_(choice) == letter) return ::fixy::some(choice);
        return ::fixy::none;
    }

    // The choice and the count of its alternatives, at each depth below size_.
    ::fixy::FixedArray<std::uint8_t, kChoices> chosen_{};
    ::fixy::FixedArray<std::uint8_t, kChoices> counts_{};
    // The choices of the list, and the choices that the execution took so far.
    std::size_t size_ = 0;
    std::size_t depth_ = 0;
    SearchPart part_{};
    std::uint32_t pad_at_end_ = 0;
};

}  // namespace crucible::test::model
