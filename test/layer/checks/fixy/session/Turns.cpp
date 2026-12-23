// The compile-time checks of fixy/session/Turns.h: the bound of the messages under way in
// each direction, and the protocols that are dialogs.

#include <fixy/session/Turns.h>

#include <fixy/session/Delegate.h>
#include <fixy/session/Projection.h>

#include <cstddef>
#include <vector>

namespace fixy::session::turns_checks {

struct Hello {};
struct Bye {};

// The bounds of the protocol are these two counts.  A count of `endless` stands for a
// direction with no bound.
inline constexpr std::size_t endless = static_cast<std::size_t>(-1);

[[nodiscard]] constexpr MessageBound bound_of(std::size_t count) noexcept {
    return count == endless ? MessageBound::none() : MessageBound{count};
}
template <typename Proto, std::size_t Sent, std::size_t Received>
concept Bounds =
    message_bounds_v<Proto>.sent == bound_of(Sent) && message_bounds_v<Proto>.received == bound_of(Received);

// Rows with no loop.
static_assert(Bounds<End, 0, 0>);
static_assert(Bounds<Send<int, End>, 1, 0> && Bounds<Recv<int, End>, 0, 1>);
static_assert(Bounds<Send<int, Send<int, Recv<int, Send<int, End>>>>, 2, 1>);

// Loops.  A loop of one direction has no bound, and a row goes on over the end of a loop.
using Dialog = Loop<Send<int, Recv<bool, Continue>>>;
static_assert(Bounds<Loop<Send<int, Continue>>, endless, 0>);
static_assert(Bounds<Loop<Send<int, Send<int, Recv<int, Continue>>>>, 2, 1>);
static_assert(Bounds<Loop<Send<int, Recv<int, Send<int, Continue>>>>, 2, 1>);
static_assert(Bounds<Send<int, Dialog>, 2, 1>);
static_assert(Bounds<Loop<Send<int, Select<Continue, Loop<Recv<int, Select<Continue, End>>>>>>, endless, 1>);

// Words.  The position of a branch and a label travel with the plain value after them.
static_assert(Bounds<Loop<Select<Send<int, Recv<int, Continue>>, End>>, 1, 1>);
static_assert(Bounds<Loop<Select<Recv<int, Continue>, End>>, 1, 1>);
static_assert(Bounds<Loop<Offer<Select<Continue, End>, End>>, 1, 1>);
static_assert(Bounds<Loop<Send<int, Select<Continue, End>>>, endless, 0>);
static_assert(Bounds<Send<Labelled<Hello, int>, Send<int, End>>, 2, 0>);
static_assert(Bounds<Send<Labelled<Bye, void>, Send<int, End>>, 1, 0>);
// Two words in a row are two messages, because each one waits for a value.
static_assert(Bounds<Loop<Select<Select<Send<int, Recv<int, Continue>>, End>, End>>, 2, 1>);
static_assert(Bounds<Send<Labelled<Bye, void>, Select<Send<int, End>, End>>, 2, 0>);
static_assert(
    Bounds<Select<Send<Labelled<Hello, int>, End>, Send<Labelled<Bye, void>, Send<Labelled<Hello, int>, End>>>, 2, 0>);

// Dialogs, and the dual of a dialog.
static_assert(is_dialog_v<Dialog> && is_dialog_v<dual_of_t<Dialog>>);
static_assert(is_dialog_v<Send<int, Loop<Recv<int, Send<int, Continue>>>>>);
static_assert(
    is_dialog_v<Loop<Select<Send<Labelled<Hello, int>, Recv<int, Continue>>, Send<Labelled<Bye, void>, End>>>>);
static_assert(!is_dialog_v<End> && !is_dialog_v<Send<int, End>> && !is_dialog_v<Loop<Send<int, Continue>>>);
// A delegation moves a session and no plain value, so its protocol is no dialog.
static_assert(!is_dialog_v<Delegate<Send<int, End>, Recv<int, End>>>);

// Capacity.
static_assert(fits_capacity_v<Dialog, 1> && !fits_capacity_v<Loop<Send<int, Continue>>, 1024>);
static_assert(fits_capacity_v<Loop<Send<int, Send<int, Recv<int, Continue>>>>, 2>
              && !fits_capacity_v<Loop<Send<int, Send<int, Recv<int, Continue>>>>, 1>);

// The first message, and a position that sends a value with no label.
static_assert(sends_first_v<Dialog> && !sends_first_v<dual_of_t<Dialog>> && !sends_first_v<End>);
static_assert(sends_first_v<Loop<Select<Recv<int, Continue>, End>>>);
static_assert(is_plain_send_v<Send<int, End>> && !is_plain_send_v<Send<Labelled<Hello, int>, End>>
              && !is_plain_send_v<Recv<int, End>> && !is_plain_send_v<Select<Send<int, End>, End>>
              && !is_plain_send_v<End>);

// The kinds of the messages: each word with the value that travels with it.
[[nodiscard]] consteval bool kinds_name_each_message() {
    using Questions = Loop<Select<Send<int, Recv<bool, Continue>>, End>>;
    std::vector<MessageKind> const sent = detail::message_kinds_of(^^Questions, transition::polarity::output);
    std::vector<MessageKind> const received = detail::message_kinds_of(^^Questions, transition::polarity::input);
    return sent
            == std::vector<MessageKind>{{.word = LabelWord{0}, .has_word = true, .value = ^^int},
                                        {.value = ^^int},
                                        {.word = LabelWord{1}, .has_word = true}}
        && received == std::vector<MessageKind>{{.value = ^^bool}};
}
static_assert(kinds_name_each_message());

}  // namespace fixy::session::turns_checks
