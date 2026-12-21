// The verdict of each door of an owner on the code of an element, by the std
// traits and by the three predicates of foundation/core/Owner.h.
//
// A door of an owner selects a guard by the question "can the move, the end or
// the assignment of an element be code of a caller".  The doors read
// MoveRunsCode, EndRunsCode and AssignRunsCode.  The std traits of a trivial
// move, a trivial end and a trivial assignment answer a wider question: they
// also refuse an element whose move or end is not trivial and runs no code of a
// caller, such as a Box of an int, and a sealed class, whose assignment is
// written and does nothing.
//
// Each row below is one element shape of the check files and the tests of the
// owners.  `by_traits` gives the verdict of each place by the std traits, and
// `by_predicates` gives the verdict by the predicates.  A row asserts that the
// two are equal, or it states each of the two, with the cause of the difference.
// So a change of the walk that moves a boundary fails here by its row.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/SegmentList.h>
#include <foundation/core/Seat.h>
#include <foundation/core/SmallList.h>
#include <foundation/core/UniqueValue.h>

#include <type_traits>

namespace {

namespace core = ::foundation::core;

// The verdict of each place for one element type.
//   checks_list_move      a FixedList compares its count after a move
//   checks_list_end       a FixedList compares its count after an end
//   checks_list_door      a FixedList compares its count in a value door
//   takes_long_arm        take_last of a FixedList moves, compares and ends
//   has_seat_turn         a Seat holds the flag of a step
//   claims_segment_tail   an append of a SegmentList takes the tail for the move
//   is_put_back           the second arm of PutBackElement admits the element
//   assigns_in_exchange   the exchange of a HeapArray assigns on its first arm
//   closes_lazy_gate      the end of a Lazy closes its gate first
struct Verdicts final {
    bool checks_list_move = false;
    bool checks_list_end = false;
    bool checks_list_door = false;
    bool takes_long_arm = false;
    bool has_seat_turn = false;
    bool claims_segment_tail = false;
    bool is_put_back = false;
    bool assigns_in_exchange = false;
    bool closes_lazy_gate = false;

    [[nodiscard]] friend constexpr bool operator==(Verdicts const&, Verdicts const&) noexcept = default;
};

template <class T>
inline constexpr bool is_trivial_move = std::is_trivially_move_constructible_v<T>;
template <class T>
inline constexpr bool is_trivial_end = std::is_trivially_destructible_v<T>;
template <class T>
inline constexpr bool is_assigned_in_place =
    std::is_nothrow_move_assignable_v<T> && !::foundation::linear::is_linear_type(^^T);

// The verdicts by the std traits.
template <class T>
[[nodiscard]] consteval Verdicts by_traits() {
    return Verdicts{
        .checks_list_move = !is_trivial_move<T>,
        .checks_list_end = !is_trivial_end<T>,
        .checks_list_door = !is_trivial_move<T> || !is_trivial_end<T> || !std::is_trivially_move_assignable_v<T>,
        .takes_long_arm = !is_trivial_move<T> || !is_trivial_end<T>,
        .has_seat_turn = !std::is_nothrow_move_assignable_v<T> && !(is_trivial_move<T> && is_trivial_end<T>),
        .claims_segment_tail = !is_trivial_move<T>,
        .is_put_back = is_trivial_move<T> && is_trivial_end<T>,
        .assigns_in_exchange = (is_trivial_move<T> && std::is_trivially_move_assignable_v<T>) || core::BareOwner<T>,
        .closes_lazy_gate = !is_trivial_end<T>,
    };
}

// The verdicts by the three predicates.  A std trait stays where a door asks if
// an end does something, or if a move is the copy of the bytes.
template <class T>
[[nodiscard]] consteval Verdicts by_predicates() {
    return Verdicts{
        .checks_list_move = core::MoveRunsCode<T>,
        .checks_list_end = core::EndRunsCode<T>,
        .checks_list_door =
            core::MoveRunsCode<T> || core::EndRunsCode<T> || (is_assigned_in_place<T> && core::AssignRunsCode<T>),
        .takes_long_arm = core::MoveRunsCode<T> || !is_trivial_end<T>,
        .has_seat_turn = !std::is_nothrow_move_assignable_v<T> && (core::MoveRunsCode<T> || core::EndRunsCode<T>),
        .claims_segment_tail = core::MoveRunsCode<T>,
        .is_put_back = !core::MoveRunsCode<T> && !core::EndRunsCode<T>,
        .assigns_in_exchange = (is_trivial_move<T> && !core::AssignRunsCode<T>) || core::BareOwner<T>,
        .closes_lazy_gate = core::EndRunsCode<T>,
    };
}

template <class T>
concept HasEqualVerdicts = by_traits<T>() == by_predicates<T>();

struct CheckBrand final {};

// ── Rows with one verdict ──────────────────────────────────────────────────

// A trivial element: no place has a guard.
struct PlainRecord final {
    int first = 0;
    long second = 0;
};
static_assert(HasEqualVerdicts<int> && HasEqualVerdicts<unsigned long> && HasEqualVerdicts<double>);
static_assert(HasEqualVerdicts<PlainRecord> && HasEqualVerdicts<core::FixedArray<int, 4>>);
static_assert(by_predicates<int>() == Verdicts{.is_put_back = true, .assigns_in_exchange = true});

// An element whose move, end and assignment are written: each place has its
// guard.
struct WritesEach final {
    int value = 0;
    WritesEach() noexcept = default;
    WritesEach(WritesEach&& other) noexcept : value{other.value} {}
    WritesEach& operator=(WritesEach&& other) noexcept {
        value = other.value;
        return *this;
    }
    ~WritesEach() { value = 0; }
};
static_assert(HasEqualVerdicts<WritesEach>);
static_assert(by_predicates<WritesEach>()
              == Verdicts{.checks_list_move = true,
                          .checks_list_end = true,
                          .checks_list_door = true,
                          .takes_long_arm = true,
                          .claims_segment_tail = true,
                          .closes_lazy_gate = true});

// A trivial move constructor and a written move assignment, as the element
// AssignCounted of the tests of a HeapArray.  The assignment is code, so a value
// door of a FixedList keeps its compare, and the exchange does not assign.
struct AssignsWithCode final {
    int value = 0;
    AssignsWithCode() noexcept = default;
    AssignsWithCode(AssignsWithCode&&) noexcept = default;
    AssignsWithCode& operator=(AssignsWithCode&& other) noexcept {
        value = other.value + 1;
        return *this;
    }
};
static_assert(HasEqualVerdicts<AssignsWithCode>);
static_assert(by_predicates<AssignsWithCode>() == Verdicts{.checks_list_door = true, .is_put_back = true});

// A written move with a trivial end, as a ViewMut, whose move empties its
// source.
struct MovesWithCode final {
    int value = 0;
    MovesWithCode() noexcept = default;
    MovesWithCode(MovesWithCode&& other) noexcept : value{other.value} { other.value = 0; }
    MovesWithCode& operator=(MovesWithCode&& other) noexcept {
        value = other.value;
        return *this;
    }
};
static_assert(HasEqualVerdicts<MovesWithCode> && HasEqualVerdicts<core::ViewMut<int, CheckBrand>>);

// An element that holds a FixedList of owners: the list writes its move and its
// end and states no type of its code, so it reads as code.
static_assert(HasEqualVerdicts<core::FixedList<core::Box<int>, 2>>);

// A payload with no assignment whose move and end are written, as the payload
// of the turn test of a Seat.
struct WritesEachAndAssignsNothing final {
    int const level = 0;
    WritesEachAndAssignsNothing() noexcept = default;
    WritesEachAndAssignsNothing(WritesEachAndAssignsNothing&& other) noexcept : level{other.level} {}
    ~WritesEachAndAssignsNothing() {}
};
static_assert(HasEqualVerdicts<WritesEachAndAssignsNothing>);
static_assert(by_predicates<WritesEachAndAssignsNothing>().has_seat_turn);

// ── Rows with two verdicts: a guard that the predicates remove ─────────────

// A sealed class: its move and its end are trivial, and its assignment is the
// written assignment of the byte seal, which does nothing.  A value door of a
// FixedList loses its compare, and the exchange of a HeapArray assigns.
struct Sealed final {
    long word = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal{};
};
template <class T>
concept ReadsAsSealed = by_traits<T>() == Verdicts{.checks_list_door = true, .is_put_back = true}
                     && by_predicates<T>() == Verdicts{.is_put_back = true, .assigns_in_exchange = true};
static_assert(ReadsAsSealed<Sealed>);
static_assert(ReadsAsSealed<core::Ref<int, CheckBrand>> && ReadsAsSealed<core::Ref<int const, CheckBrand>>);
static_assert(ReadsAsSealed<core::View<int const>> && ReadsAsSealed<core::Index<4096>>);

// An owner on the core whose release runs no code of an element.  Its move and
// its end are not trivial, and they run no code of a caller.  Each compare of a
// FixedList goes, a SegmentList keeps its tail, the end of a Lazy closes no
// gate, and the second arm of PutBackElement admits it.  take_last keeps its
// long arm, because the end of the moved-from owner is a call.
template <class T>
concept ReadsAsQuietOwner =
    by_traits<T>()
        == Verdicts{.checks_list_move = true,
                    .checks_list_end = true,
                    .checks_list_door = true,
                    .takes_long_arm = true,
                    .claims_segment_tail = true,
                    .assigns_in_exchange = true,
                    .closes_lazy_gate = true}
    && by_predicates<T>() == Verdicts{.takes_long_arm = true, .is_put_back = true, .assigns_in_exchange = true};
static_assert(ReadsAsQuietOwner<core::Box<int>> && ReadsAsQuietOwner<core::Box<unsigned long>>);
static_assert(ReadsAsQuietOwner<core::HeapArray<int>> && ReadsAsQuietOwner<core::SegmentList<int>>);
static_assert(ReadsAsQuietOwner<core::SmallList<int, 2>>);

// A class that leaves its move, its end and its assignment to such owners.  It
// is no bare owner, so the exchange does not assign it.
struct HoldsOwners final {
    core::HeapArray<int> first{};
    core::HeapArray<long> second{};
    int label = 0;
};
static_assert(by_traits<HoldsOwners>()
              == Verdicts{.checks_list_move = true,
                          .checks_list_end = true,
                          .checks_list_door = true,
                          .takes_long_arm = true,
                          .claims_segment_tail = true,
                          .closes_lazy_gate = true});
static_assert(by_predicates<HoldsOwners>() == Verdicts{.takes_long_arm = true, .is_put_back = true});

// The same class with a const member has no assignment, so a Seat of it ends
// and starts its payload.  The flag of the step goes, because the end and the
// move run no code of a caller.
struct HoldsAnOwnerAndAConst final {
    core::HeapArray<int> rows{};
    int const level = 0;
};
static_assert(by_traits<HoldsAnOwnerAndAConst>().has_seat_turn
              && !by_predicates<HoldsAnOwnerAndAConst>().has_seat_turn);
static_assert(!by_traits<HoldsAnOwnerAndAConst>().is_put_back && by_predicates<HoldsAnOwnerAndAConst>().is_put_back);

// An owning Option of an owner states the type of its code, so it reads as its
// payload.  A UniqueValue states its value, whose move and end are trivial, so
// take_last takes its short arm too.
static_assert(!core::MoveRunsCode<core::Option<core::Box<int>>> && !core::EndRunsCode<core::Option<core::Box<int>>>);
static_assert(!core::AssignRunsCode<core::Option<core::Box<int>>>);
static_assert(by_traits<core::Option<core::Box<int>>>().checks_list_door
              && !by_predicates<core::Option<core::Box<int>>>().checks_list_door);
static_assert(by_traits<core::UniqueValue<int>>()
              == Verdicts{.checks_list_move = true,
                          .checks_list_door = true,
                          .takes_long_arm = true,
                          .claims_segment_tail = true});
static_assert(by_predicates<core::UniqueValue<int>>() == Verdicts{.is_put_back = true});

// An element whose move and end are trivial and that a value door of a
// FixedList never assigns: a class with a const member, which has no
// assignment, and a linear token, which no door assigns in place.  So the
// assignment is no event of the door, and the compare goes.
struct AssignsNothing final {
    int const level = 0;
};
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] LinearToken final {
    int label = 0;
    constexpr explicit LinearToken(int given) noexcept : label{given} {}
    constexpr LinearToken(LinearToken&&) noexcept = default;
    // A linear class gives a user-provided move assignment, so it is not
    // trivially copyable (is_linear_type of foundation/Linear.h).
    constexpr LinearToken& operator=(LinearToken&& other) noexcept {
        label = other.label;
        return *this;
    }
    LinearToken(LinearToken const&) = delete("a token has one holder");
    LinearToken& operator=(LinearToken const&) = delete("a token has one holder");
};
template <class T>
concept ReadsAsNeverAssigned = by_traits<T>() == Verdicts{.checks_list_door = true, .is_put_back = true}
                            && by_predicates<T>() == Verdicts{.is_put_back = true};
static_assert(ReadsAsNeverAssigned<AssignsNothing> && ReadsAsNeverAssigned<LinearToken>);
static_assert(core::AssignRunsCode<AssignsNothing> && !is_assigned_in_place<AssignsNothing>);

// ── No element gets a new guard ────────────────────────────────────────────

// MoveRunsCode holds the end of the moved-from object, so a class with a
// defaulted move constructor and a written end runs code at a move.  The std
// trait of a trivial move constructor is false for such a class too, because the
// compiler reads the end of the object as a part of its construction.  So each
// place that asked that trait had its guard for the class, and the row has one
// verdict.
struct EndsWithCode final {
    int value = 0;
    EndsWithCode() noexcept = default;
    EndsWithCode(EndsWithCode&&) noexcept = default;
    EndsWithCode& operator=(EndsWithCode&&) noexcept = default;
    ~EndsWithCode() { value = 0; }
};
static_assert(!std::is_trivially_move_constructible_v<EndsWithCode> && core::MoveRunsCode<EndsWithCode>);
static_assert(HasEqualVerdicts<EndsWithCode>);
static_assert(by_predicates<EndsWithCode>()
              == Verdicts{.checks_list_move = true,
                          .checks_list_end = true,
                          .checks_list_door = true,
                          .takes_long_arm = true,
                          .claims_segment_tail = true,
                          .closes_lazy_gate = true});

// ── The verdicts against the headers ───────────────────────────────────────

// by_predicates holds a copy of the formula of each place.  Where a public
// trait or a size of a header shows the verdict of the place, the row of each
// element above is checked against the header too, so a change of a header
// that moves a boundary fails here.  PutBackElement of Array.h is public, and
// the size of a Seat shows its turn.  The checks of a FixedList, the arm of
// take_last, the claim of a SegmentList, the arm of an exchange and the gate of
// a Lazy are private, and no size shows them, so only the copy reads them.
template <class T>
concept PutsBackAsTheHeader =
    core::PutBackElement<T> == (std::is_nothrow_move_assignable_v<T> || by_predicates<T>().is_put_back);
template <class... Ts>
concept EachPutsBackAsTheHeader = (PutsBackAsTheHeader<Ts> && ...);
static_assert(EachPutsBackAsTheHeader<int, unsigned long, double, PlainRecord, core::FixedArray<int, 4>, WritesEach,
                                      AssignsWithCode, MovesWithCode, core::ViewMut<int, CheckBrand>,
                                      core::FixedList<core::Box<int>, 2>, WritesEachAndAssignsNothing>);
static_assert(
    EachPutsBackAsTheHeader<Sealed, core::Ref<int, CheckBrand>, core::Ref<int const, CheckBrand>, core::View<int const>,
                            core::Index<4096>, core::Box<int>, core::Box<unsigned long>, core::HeapArray<int>,
                            core::SegmentList<int>, core::SmallList<int, 2>>);
static_assert(EachPutsBackAsTheHeader<HoldsOwners, HoldsAnOwnerAndAConst, core::Option<core::Box<int>>,
                                      core::UniqueValue<int>, AssignsNothing, LinearToken, EndsWithCode>);
// The turn of a Seat is a byte beside the payload when the step runs code over
// free storage.
template <class T>
concept HasSeatTurnAsTheHeader = (sizeof(core::Seat<T>) > sizeof(T)) == by_predicates<T>().has_seat_turn;
static_assert(HasSeatTurnAsTheHeader<WritesEachAndAssignsNothing> && HasSeatTurnAsTheHeader<HoldsAnOwnerAndAConst>);
static_assert(HasSeatTurnAsTheHeader<PlainRecord> && HasSeatTurnAsTheHeader<core::Box<int>>);

}  // namespace

int main() { return 0; }
