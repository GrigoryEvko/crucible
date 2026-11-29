// The compile-time checks of foundation/core/Verbs.h.

#include <foundation/core/Verbs.h>

namespace foundation::core::detail::verbs_checks {

// The list of the probes below: two names of a family.
inline constexpr TextView probe_names{"is_full count"};

// A type that gives only verbs, language protocols and listed names.
class Closed {
    int held_ = 0;

public:
    constexpr Closed() noexcept = default;
    constexpr Closed(Closed const&) noexcept = default;
    constexpr Closed& operator=(Closed const&) noexcept = default;
    constexpr ~Closed() = default;

    [[nodiscard]] constexpr bool is_full() const noexcept { return held_ != 0; }
    [[nodiscard]] constexpr int count() const noexcept { return held_; }
    [[nodiscard]] constexpr int size() const noexcept { return held_; }
    template <class Arm>
    constexpr int match(Arm&& arm) const noexcept {
        return arm(held_);
    }
    [[nodiscard]] constexpr bool operator==(Closed const&) const noexcept = default;
};
CRUCIBLE_CLOSED_SURFACE(probe_names, Closed);

// A private member is outside the surface.
class PrivateName {
    [[nodiscard]] constexpr int has_value() const noexcept { return 0; }

public:
    [[nodiscard]] constexpr int count() const noexcept { return has_value(); }
};
CRUCIBLE_CLOSED_SURFACE(probe_names, PrivateName);

// A member with a name of no list is refused, and so is each other shape
// outside the lists.
struct OpenName {
    [[nodiscard]] constexpr bool has_value() const noexcept { return false; }
};
struct OpenData {
    int count = 0;
    int held = 0;
};
struct OpenType {
    using value_type = int;
};
struct OpenConversion {
    explicit constexpr operator bool() const noexcept { return false; }
};
struct OpenDereference {
    constexpr int operator*() const noexcept { return 0; }
};
struct OpenArrow {
    constexpr OpenName operator->() const noexcept { return OpenName{}; }
};
struct OpenIncrement {
    constexpr OpenIncrement& operator++() noexcept { return *this; }
};
struct OpenCall {
    constexpr int operator()() const noexcept { return 0; }
};
struct OpenPlus {
    constexpr int operator+(OpenPlus) const noexcept { return 0; }
};
static_assert(!closed_surface<OpenName>(probe_names).is_closed());
static_assert(!closed_surface<OpenData>(probe_names).is_closed());
static_assert(!closed_surface<OpenType>(probe_names).is_closed());
static_assert(!closed_surface<OpenConversion>(probe_names).is_closed());
static_assert(!closed_surface<OpenDereference>(probe_names).is_closed());
static_assert(!closed_surface<OpenArrow>(probe_names).is_closed());
static_assert(!closed_surface<OpenIncrement>(probe_names).is_closed());
static_assert(!closed_surface<OpenCall>(probe_names).is_closed());
static_assert(!closed_surface<OpenPlus>(probe_names).is_closed());

// A data member with a listed name is a listed name.
static_assert(!closed_surface<OpenData>(TextView{"count"}).is_closed());
static_assert(closed_surface<OpenData>(TextView{"count held"}).is_closed());

// A name matches a whole name of a list, and not a part of one.
static_assert(!closed_surface<OpenName>(TextView{"has_value_or has"}).is_closed());
static_assert(closed_surface<OpenName>(TextView{"has has_value"}).is_closed());

// The grants give the dereference and the cursor, and nothing else.
static_assert(closed_surface<OpenDereference, DereferenceProtocol>(probe_names).is_closed());
static_assert(closed_surface<OpenDereference, CursorProtocol>(probe_names).is_closed());
static_assert(closed_surface<OpenArrow, DereferenceProtocol>(probe_names).is_closed());
static_assert(!closed_surface<OpenArrow, CursorProtocol>(probe_names).is_closed());
static_assert(closed_surface<OpenIncrement, CursorProtocol>(probe_names).is_closed());
static_assert(!closed_surface<OpenIncrement, DereferenceProtocol>(probe_names).is_closed());
static_assert(!closed_surface<OpenCall, DereferenceProtocol, CursorProtocol>(probe_names).is_closed());

// A public base adds its surface, and a private base adds none.
struct PublicBase : OpenName {};
struct PrivateBase : private OpenName {};
static_assert(!closed_surface<PublicBase>(probe_names).is_closed());
static_assert(closed_surface<PrivateBase>(probe_names).is_closed());

// The verdict names the member and the type.
[[nodiscard]] consteval bool verdict_reads(SurfaceVerdict const& verdict, TextView expected) noexcept {
    return verdict.view() == expected;
}
static_assert(verdict_reads(closed_surface<OpenType>(probe_names),
                            "the public member foundation::core::detail::verbs_checks::OpenType::value_type {aka int} "
                            "of foundation::core::detail::verbs_checks::OpenType is no shared verb, no language "
                            "protocol and no name of the family list"));
static_assert(closed_surface<Closed>(probe_names).size() == 0);
static_assert(verdict_reads(closed_surface<Closed>(probe_names), ""));

// The verdict itself gives only its test, and the text that static_assert
// prints.
CRUCIBLE_CLOSED_SURFACE(TextView{"is_closed data"}, SurfaceVerdict);

// Each name of the table that a member can take is a shared verb, so a
// family list does not name it.
class TableNames {
    int held_ = 0;

public:
    [[nodiscard]] constexpr bool is_empty() const noexcept { return held_ == 0; }
    [[nodiscard]] constexpr int& get_mut() noexcept { return held_; }
    [[nodiscard]] constexpr int window() const noexcept { return held_; }
    [[nodiscard]] constexpr int read() const noexcept { return held_; }
    constexpr void write(int value) noexcept { held_ = value; }
    template <class Body>
    constexpr void with_mut(Body&& body) noexcept {
        body(held_);
    }
};
CRUCIBLE_CLOSED_SURFACE(TextView{""}, TableNames);

// A retired name is refused, also when the family list names it, and for
// each kind of member.
struct RetiredFunction {
    [[nodiscard]] constexpr int front() const noexcept { return 0; }
};
struct RetiredData {
    int cspan = 0;
};
struct RetiredType {
    using front = int;
};
struct RetiredTemplate {
    template <class T>
    [[nodiscard]] constexpr T raw_ptr() const noexcept {
        return T{};
    }
};
inline constexpr TextView retired_names{"span cspan raw_ptr carrier front back"};
static_assert(!closed_surface<RetiredFunction>(retired_names).is_closed());
static_assert(!closed_surface<RetiredData>(retired_names).is_closed());
static_assert(!closed_surface<RetiredType>(retired_names).is_closed());
static_assert(!closed_surface<RetiredTemplate>(retired_names).is_closed());

// span, back and carrier have a second meaning in the base, so a family list
// can admit them.
struct SecondMeaning {
    int carrier = 0;
    [[nodiscard]] constexpr int span() const noexcept { return 0; }
    [[nodiscard]] constexpr int back() const noexcept { return 0; }
};
static_assert(closed_surface<SecondMeaning>(retired_names).is_closed());
static_assert(!closed_surface<SecondMeaning>(TextView{""}).is_closed());
static_assert(verdict_reads(closed_surface<RetiredFunction>(retired_names),
                            "the public member constexpr int "
                            "foundation::core::detail::verbs_checks::RetiredFunction::front() const of "
                            "foundation::core::detail::verbs_checks::RetiredFunction has a name that the verb table "
                            "retires"));

// A member function into_* consumes its object: it is && qualified or
// static.  The check reads only the name of a member template.
struct ConsumeByMove {
    [[nodiscard]] constexpr int into_number() && noexcept { return 0; }
};
struct ConsumeByStatic {
    [[nodiscard]] static constexpr int into_number(ConsumeByStatic&&) noexcept { return 0; }
};
struct ConsumeByTemplate {
    template <class T>
    [[nodiscard]] constexpr T into_number() const noexcept {
        return T{};
    }
};
struct ConsumeKeepsConst {
    [[nodiscard]] constexpr int into_number() const noexcept { return 0; }
};
struct ConsumeKeepsReference {
    [[nodiscard]] constexpr int into_number() & noexcept { return 0; }
};
inline constexpr TextView consume_names{"into_number"};
CRUCIBLE_CLOSED_SURFACE(consume_names, ConsumeByMove);
CRUCIBLE_CLOSED_SURFACE(consume_names, ConsumeByStatic);
CRUCIBLE_CLOSED_SURFACE(consume_names, ConsumeByTemplate);
static_assert(!closed_surface<ConsumeKeepsConst>(consume_names).is_closed());
static_assert(!closed_surface<ConsumeKeepsReference>(consume_names).is_closed());
static_assert(!closed_surface<ConsumeByMove>(TextView{""}).is_closed());

// The two lines of a count: size() and is_empty() with a bool, and no
// retired empty().
struct CountByTable {
    [[nodiscard]] constexpr std::size_t size() const noexcept { return 0; }
    [[nodiscard]] constexpr bool is_empty() const noexcept { return true; }
};
struct CountWithNoQuestion {
    [[nodiscard]] constexpr std::size_t size() const noexcept { return 0; }
};
struct CountWithNumberQuestion {
    [[nodiscard]] constexpr std::size_t size() const noexcept { return 0; }
    [[nodiscard]] constexpr int is_empty() const noexcept { return 1; }
};
struct CountWithRetiredQuestion {
    [[nodiscard]] constexpr std::size_t size() const noexcept { return 0; }
    [[nodiscard]] constexpr bool is_empty() const noexcept { return true; }
    [[nodiscard]] constexpr bool empty() const noexcept { return true; }
};
struct CountOfMutableOnly {
    [[nodiscard]] constexpr std::size_t size() noexcept { return 0; }
    [[nodiscard]] constexpr bool is_empty() noexcept { return true; }
};
struct QuestionWithNoCount {
    [[nodiscard]] constexpr bool is_empty() const noexcept { return true; }
};
// The empty value of a niche has the retired name with a different form.
struct NicheForm {
    [[nodiscard]] static constexpr int empty(int key) noexcept { return key; }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return 0; }
    [[nodiscard]] constexpr bool is_empty() const noexcept { return true; }
};
static_assert(CountsByVerbTable<CountByTable>);
static_assert(HasSize<CountWithNoQuestion> && !HasIsEmpty<CountWithNoQuestion>);
static_assert(!CountsByVerbTable<CountWithNoQuestion>);
static_assert(!HasIsEmpty<CountWithNumberQuestion> && !CountsByVerbTable<CountWithNumberQuestion>);
static_assert(HasRetiredEmpty<CountWithRetiredQuestion> && !CountsByVerbTable<CountWithRetiredQuestion>);
static_assert(!HasSize<CountOfMutableOnly> && !HasIsEmpty<CountOfMutableOnly>);
static_assert(HasIsEmpty<QuestionWithNoCount> && !CountsByVerbTable<QuestionWithNoCount>);
static_assert(!HasRetiredEmpty<NicheForm> && CountsByVerbTable<NicheForm>);

// A TextView and a SurfaceVerdict give size(), and none gives the retired
// empty().
static_assert(HasSize<TextView> && !HasRetiredEmpty<TextView>);
static_assert(HasSize<SurfaceVerdict> && !HasRetiredEmpty<SurfaceVerdict>);

}  // namespace foundation::core::detail::verbs_checks
