// The compile-time checks of fixy/session/Admission.h.

#include <fixy/session/Admission.h>

#include <fixy/Core.h>
#include <fixy/Qtt.h>

namespace fixy::session::detail::admission_checks {

// The Resources of these checks.  A Resource with plain values has no borrow
// slot, and each other one has one.
struct Counts {
    int sent = 0;
};
struct HoldsAView {
    ::fixy::View<int const> note{};
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
struct SomeBrand {};
struct Words {
    ::fixy::FixedList<int, 4> values{};
};
struct NamesWords {
    ::fixy::Ref<Words, SomeBrand> words;
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
struct Notes {
    ::fixy::View<int const> note{};
};
struct NamesNotes {
    ::fixy::Ref<Notes, SomeBrand> notes;
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
struct ReadsNotes {
    ::fixy::Ref<Notes const, SomeBrand> notes;
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
struct HoldsAMutableView {
    mutable ::fixy::View<int const> note{};
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
struct NamesConstNotes {
    ::fixy::View<int const> const name{};
    ::fixy::FixedList<int, 4> values{};
};
struct NamesAConstBorrow {
    ::fixy::Ref<NamesConstNotes, SomeBrand> notes;
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
struct CallsBack {
    ::fixy::CallRef<void(::fixy::View<int const>) noexcept> const& on_note;
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
struct CountsInPlace {
    ::fixy::View<int const> note{};
    mutable int place = 0;
    [[no_unique_address]] MoveOnlyResource one_holder{};
};
struct PinnedCounts : ::foundation::Pinned<PinnedCounts> {
    int sent = 0;
};
struct PinnedNote : ::foundation::Pinned<PinnedNote> {
    ::fixy::View<int const> note{};
};
struct SomeChannel {};
struct Pole {
    using channel_type = SomeChannel;
    ::fixy::View<int const> note{};
    [[no_unique_address]] MoveOnlyResource one_holder{};
};

// A transport writes a Resource with no borrow slot, and it gets each other
// Resource as const, also one that the session holds by reference.
static_assert(std::is_same_v<LentResource<Counts>, Counts>
              && std::is_same_v<LentResource<PinnedCounts&>, PinnedCounts>);
static_assert(std::is_same_v<LentResource<HoldsAView>, HoldsAView const>);
static_assert(std::is_same_v<LentResource<NamesWords>, NamesWords const>);
static_assert(std::is_same_v<LentResource<PinnedNote&>, PinnedNote const>);
// Only the pole table of the base gets a pole, and it moves the place of it.
static_assert(std::is_same_v<LentResource<Pole>, Pole>);
// A handle shows its Resource by the same rule, and it shows a pole as const,
// because no caller writes one.
static_assert(std::is_same_v<ShownResource<Counts>, Counts>
              && std::is_same_v<ShownResource<PinnedCounts&>, PinnedCounts>);
static_assert(std::is_same_v<ShownResource<HoldsAView>, HoldsAView const>
              && std::is_same_v<ShownResource<NamesWords>, NamesWords const>
              && std::is_same_v<ShownResource<PinnedNote&>, PinnedNote const>);
static_assert(std::is_same_v<ShownResource<Pole>, Pole const>);
// The form of the loan is its own form, so a function that takes it can ask it.
static_assert(IsLentForm<Counts> && IsLentForm<HoldsAView const> && !IsLentForm<HoldsAView>);

// A struct that holds a token owes nothing, because the end of the token is a door.  An Option of
// a token and a struct inside a struct state no such end, so a session gives them back.
struct TokenTag {
    using permission_row = ::foundation::effects::Row<>;
};
using Token = ::foundation::permissions::Permission<TokenTag, SomeBrand>;
template <class Held>
struct Holds {
    Held held;
    int count = 0;
};
static_assert(::foundation::linear::LinearValue<Holds<Token>> && EndsWithNoConsumer<Holds<Token>>);
static_assert(EndsWithNoConsumer<Token> && EndsWithNoConsumer<Counts> && EndsWithNoConsumer<Holds<Token>&>);
static_assert(!EndsWithNoConsumer<Holds<::fixy::Option<Token>>> && !EndsWithNoConsumer<::fixy::Option<Token>>);
static_assert(!EndsWithNoConsumer<Holds<Holds<Token>>>);
// A struct that states that it owes a consume owes it, also with no annotation linear and with
// members that owe nothing.
template <class Held>
struct[[= ::foundation::linear::owes_consume{}]] Owes {
    Held held;
};
static_assert(!EndsWithNoConsumer<Owes<Token>> && !EndsWithNoConsumer<Owes<Counts>>
              && EndsWithNoConsumer<Owes<Token>&>);
// A fork takes no linear Resource, also none that owes nothing.
static_assert(ForkTakesResource<Counts> && ForkTakesResource<Holds<Token>&> && !ForkTakesResource<Holds<Token>>);
static_assert(!EndsWithNoConsumer<::fixy::Linear<int>> && !EndsWithNoConsumer<Holds<::fixy::Linear<int>>>);

// A session takes a Resource that keeps no borrow behind const: a View in the
// Resource itself, a Ref of plain values, of const or of an object whose View
// is a const member, and a mutable number.
static_assert(PlainSessionResource<Counts> && PlainSessionResource<HoldsAView> && PlainSessionResource<NamesWords>);
static_assert(PlainSessionResource<ReadsNotes> && PlainSessionResource<NamesAConstBorrow>
              && PlainSessionResource<CountsInPlace>);
static_assert(PlainSessionResource<PinnedCounts&> && PlainSessionResource<PinnedNote&>);
// It refuses one that can keep a borrow there, or behind an erased object.
static_assert(!PlainSessionResource<NamesNotes> && !PlainSessionResource<HoldsAMutableView>);
static_assert(!PlainSessionResource<CallsBack>);

}  // namespace fixy::session::detail::admission_checks
