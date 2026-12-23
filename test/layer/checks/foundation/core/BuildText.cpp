// The compile-time checks of foundation/core/BuildText.h.

#include <foundation/core/BuildText.h>

#include <type_traits>

namespace foundation::core {

namespace detail::build_text_checks {

struct Named {};

// A text of a constant evaluation takes the characters of a TextView, and its
// static text has a zero after the last character.  An empty text gives an
// empty view.
[[nodiscard]] consteval TextView build_static_text(TextView part) {
    ::foundation::reflect::ConstevalText text{"of "};
    append_text(text, part);
    append_text(text, TextView{});
    append_text(text, ".");
    return mint_static_text(text);
}
inline constexpr TextView kBuilt = build_static_text(identifier_text(^^Named));
static_assert(kBuilt == TextView{"of Named."});
static_assert(text_first_(kBuilt)[kBuilt.size()] == '\0');
static_assert(mint_static_text(::foundation::reflect::ConstevalText{}) == TextView{});

// The message of a static_assert has the characters and the count of its text.
// A TextView converts to a message only where the code names it.
inline constexpr BuildMessage kMessage{kBuilt};
static_assert(kMessage.size() == kBuilt.size() && kMessage.data() == text_first_(kBuilt));
static_assert(BuildMessage{}.size() == 0);
static_assert(kBuilt.size() != 0, kMessage);
static_assert(!std::is_convertible_v<TextView, BuildMessage>);

// A built text gives the same message, with an anchor and without one, and an
// empty text gives the empty message.
static_assert(build_message(::foundation::reflect::ConstevalText{"of Named."}).data() == kMessage.data());
static_assert(build_message<Named>(::foundation::reflect::ConstevalText{"of Named."}).data() == kMessage.data());
static_assert(build_message(::foundation::reflect::ConstevalText{}).size() == 0);
static_assert(build_message<Named>(::foundation::reflect::ConstevalText{}).size() == 0);

// The message on a refusal is the text of the builder for its arguments.  An
// admitted assertion gives the empty message, and it makes no specialization
// of the builder: the one for int has a body that no constant evaluation
// passes.
void only_a_refusal_makes_the_builder() noexcept;
template <class Refused>
[[nodiscard]] consteval TextView refusal_text_of() noexcept {
    if constexpr (std::is_same_v<Refused, int>) only_a_refusal_makes_the_builder();
    return build_static_text(identifier_text(^^Refused));
}
static_assert(message_on_refusal(false, ^^refusal_text_of, {^^Named}).data() == kMessage.data());
static_assert(message_on_refusal(true, ^^refusal_text_of, {^^Named}).size() == 0);
static_assert(message_on_refusal(true, ^^refusal_text_of, {^^int}).size() == 0);

}  // namespace detail::build_text_checks

}  // namespace foundation::core
