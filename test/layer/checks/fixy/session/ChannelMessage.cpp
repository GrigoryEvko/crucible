// The compile-time checks of fixy/session/ChannelMessage.h: the type of the messages of a
// direction, and the word and the value that a message gives back.

#include <fixy/session/ChannelMessage.h>
#include <fixy/session/Projection.h>

#include <foundation/core/RingCells.h>

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace fixy::session::channel_message_checks {

struct Accepted {};
struct Refused {};
struct Closed {};

struct Pair {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    [[nodiscard]] constexpr bool operator==(Pair const&) const noexcept = default;
};

// The type of the messages (the form).
using Bare = Loop<Send<Pair, Recv<std::uint32_t, Continue>>>;
static_assert(std::same_as<sent_message_t<Bare>, Pair> && std::same_as<received_message_t<Bare>, std::uint32_t>);
using Words = Loop<Select<Continue, End>>;
static_assert(std::same_as<sent_message_t<Words>, LabelWord> && std::is_void_v<received_message_t<Words>>);

using Questions = Loop<Select<Send<std::uint32_t, Recv<Pair, Continue>>, End>>;
using Judge = Loop<Select<Send<Labelled<Accepted, Pair>, Continue>, Send<Labelled<Refused, std::uint32_t>, Continue>,
                          Send<Labelled<Closed, void>, End>>>;
using Judgment = sent_message_t<Judge>;

// Both sides name one type, and a ring takes it.  The kind and the value take two words for
// a value of one word, and the store of more than one type has the size of the largest one.
static_assert(std::same_as<sent_message_t<Questions>, received_message_t<dual_of_t<Questions>>>);
static_assert(std::same_as<Judgment, received_message_t<dual_of_t<Judge>>>);
static_assert(sizeof(sent_message_t<Questions>) == 16 && sizeof(Judgment) == 24);
static_assert(::foundation::core::RingCellValue<sent_message_t<Questions>>
              && ::foundation::core::RingCellValue<Judgment>);

// An Option of a message has the size of the message, and its copy is a copy of its bytes.  So
// the ABI gives back an Option of a message of two words in two registers.
template <typename Message>
concept TravelsAlone = sizeof(::foundation::core::Option<Message>) == sizeof(Message)
                    && std::is_trivially_copyable_v<::foundation::core::Option<Message>>;
static_assert(TravelsAlone<sent_message_t<Questions>> && TravelsAlone<Judgment>);

// A message gives back its word and its value.  The first question of this protocol has no word.
using FirstBare = Send<std::uint32_t, Recv<Pair, Questions>>;
[[nodiscard]] consteval bool gives_back_what_it_took() {
    using Question = sent_message_t<FirstBare>;
    LabelWord const goes_on{0};
    LabelWord const ends{1};
    Question const both = Question::of_both(goes_on, std::uint32_t{7});
    Question const word = Question::of_word(ends);
    Question const value = Question::of_value(std::uint32_t{9});
    return both.word() == goes_on && both.has_value() && both.value<std::uint32_t>() == 7 && word.word() == ends
        && !word.has_value() && value.has_value() && value.value<std::uint32_t>() == 9;
}
static_assert(gives_back_what_it_took());

[[nodiscard]] consteval bool keeps_values_of_two_types() {
    constexpr LabelWord accepted = step_wire_word_v<Send<Labelled<Accepted, Pair>, End>>;
    constexpr LabelWord refused = step_wire_word_v<Send<Labelled<Refused, std::uint32_t>, End>>;
    constexpr LabelWord closed = step_wire_word_v<Send<Labelled<Closed, void>, End>>;
    Pair const pair{.first = 3, .second = 4};
    Judgment const large = Judgment::of_both(accepted, pair);
    Judgment const small = Judgment::of_both(refused, std::uint32_t{5});
    Judgment const none = Judgment::of_word(closed);
    return large.word() == accepted && large.value<Pair>() == pair && small.word() == refused
        && small.value<std::uint32_t>() == 5 && none.word() == closed && !none.has_value();
}
static_assert(keeps_values_of_two_types());

// A value that always follows a word, or that has a label, has no message without its word.
static_assert(!Judgment::sends_alone<Pair>() && !sent_message_t<Questions>::sends_alone<std::uint32_t>()
              && sent_message_t<FirstBare>::sends_alone<std::uint32_t>());

// The type of the values, when the direction has one.
static_assert(std::same_as<sent_message_t<Questions>::sole_value_type, std::uint32_t>
              && std::is_void_v<Judgment::sole_value_type>);

}  // namespace fixy::session::channel_message_checks
