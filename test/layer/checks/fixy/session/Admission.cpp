// The compile-time checks of fixy/session/Admission.h.

#include <fixy/session/Admission.h>

#include <fixy/Core.h>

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
// The form of the loan is its own form, so a function that takes it can ask it.
static_assert(IsLentForm<Counts> && IsLentForm<HoldsAView const> && !IsLentForm<HoldsAView>);

// A session takes a Resource that keeps no borrow behind const: a View in the
// Resource itself, a Ref of plain values or of const, and a mutable number.
static_assert(PlainSessionResource<Counts> && PlainSessionResource<HoldsAView> && PlainSessionResource<NamesWords>);
static_assert(PlainSessionResource<ReadsNotes> && PlainSessionResource<CountsInPlace>);
static_assert(PlainSessionResource<PinnedCounts&> && PlainSessionResource<PinnedNote&>);
// It refuses one that can keep a borrow there.
static_assert(!PlainSessionResource<NamesNotes> && !PlainSessionResource<HoldsAMutableView>);

}  // namespace fixy::session::detail::admission_checks
