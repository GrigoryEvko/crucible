// The compile-time checks of foundation/core/ScopeMint.h.

#include <foundation/core/ScopeMint.h>

#include <meta>
#include <type_traits>

namespace foundation::core {

namespace detail::scope_mint_checks {

// A branded value: a specialization that names its brand in a type argument.
template <class Brand>
struct Holder {
    using brand_type = Brand;
    int raw = 0;
};

// A brand that is no scope brand.
struct NamedBrand final {};

// A body of the mint below: it takes a pointer of the brand of the scope.
template <class Body, class Brand>
using body_result_t = std::invoke_result_t<Body&&, Brand*>;

template <class Body, class Brand>
concept ScopeBody = std::is_nothrow_invocable_v<Body&&, Brand*> && LeavesScope<body_result_t<Body, Brand>, Brand>;

template <class... Refused>
concept NamesNoArgument = sizeof...(Refused) == 0;

// A scope mint with the result gate of this header.
template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && ScopeBody<Body, Fresh>
[[nodiscard]] constexpr scope_result_t<Fresh, body_result_t<Body, Fresh>> mint_probe_scope(Body&& body) noexcept {
    return static_cast<Body&&>(body)(static_cast<Fresh*>(nullptr));
}

// The brand gate on plain types, and on a brand that is no scope brand.
static_assert(LeavesScope<void, NamedBrand>);
static_assert(LeavesScope<int, NamedBrand>);
static_assert(LeavesScope<Holder<int>, NamedBrand>);
static_assert(!LeavesScope<NamedBrand, NamedBrand>);
static_assert(!LeavesScope<Holder<NamedBrand>, NamedBrand>);
static_assert(!LeavesScope<Holder<NamedBrand> const&, NamedBrand>);
static_assert(!LeavesScope<Holder<Holder<NamedBrand>*>, NamedBrand>);

// The gate on scope brands: the brand at each depth of the template
// arguments, the captures of a closure and the fields of a local class.  A
// second scope brand leaves the scope of the first.  The brands are template
// parameters, as in the body of a scope mint.
template <class Scope, class Other>
consteval bool reads_scope_brands() {
    static_assert(is_scope_brand_(^^Scope));
    static_assert(LeavesScope<int, Scope>);
    static_assert(!LeavesScope<Holder<Scope>, Scope>);
    static_assert(LeavesScope<Holder<Other>, Scope>);
    auto const capture = [held = Holder<Scope>{}] noexcept { return held.raw; };
    static_assert(!LeavesScope<decltype(capture), Scope>);
    auto const other_capture = [held = Holder<Other>{}] noexcept { return held.raw; };
    static_assert(LeavesScope<decltype(other_capture), Scope>);
    struct Local {
        Holder<Scope> field{};
    };
    static_assert(!LeavesScope<Local, Scope>);
    struct LocalOfOther {
        Holder<Other> field{};
    };
    static_assert(LeavesScope<LocalOfOther, Scope>);
    return true;
}

consteval bool reads_two_scope_brands() {
    using FirstScope = CRUCIBLE_SCOPE_BRAND;
    using SecondScope = CRUCIBLE_SCOPE_BRAND;
    return reads_scope_brands<FirstScope, SecondScope>();
}
static_assert(reads_two_scope_brands());

// Classes whose name shows a type in a place that is no type argument of the class.
template <class Value>
struct Table {
    struct Row {
        Value value{};
    };
    template <class Column>
    struct Cell {
        Column column{};
    };
    enum class Mark : unsigned char {
        first
    };
};
template <std::meta::info Type>
struct Reflected {
    typename[:Type:] value;
};
template <std::meta::info Type>
struct Position {
    int raw = 0;
};
template <auto Make>
struct Made {
    decltype(Make()) value;
};
template <template <class> class Family>
struct Applied {
    Family<int> value{};
};
template <auto Count, class Value>
struct Counted {
    Value value{};
};
template <class Life>
struct HeldByBody;
template <class Name, class Body>
struct HeldByBody<::foundation::brand::CallLife<Name, Body>> {
    Body value{};
};

// The gate reads each of these places, and the same class with a value of a different
// scope leaves the scope.  The gate with no brand, which the doors that hide a type
// ask, gives the same answer.  The fixtures neg_core_bump_arena_scope_gives_a_* hold
// the unions.  An enumerator holds a number.
template <class Held, class Clear, class Scope>
inline constexpr bool is_refused_v =
    !LeavesScope<Held, Scope> && LeavesScope<Clear, Scope> && holds_scope_brand_(^^Held);
template <class Scope, class Other>
consteval bool reads_each_place_of_a_name() {
    using Held = Holder<Scope>;
    using Clear = Holder<Other>;
    using HeldTable = Table<Held>;
    using ClearTable = Table<Clear>;
    static_assert(is_refused_v<typename HeldTable::Row, typename ClearTable::Row, Scope>);
    static_assert(is_refused_v<typename HeldTable::template Cell<int>, typename ClearTable::template Cell<int>, Scope>);
    static_assert(is_refused_v<Reflected<^^Held>, Reflected<^^Clear>, Scope>);
    static_assert(is_refused_v<Position<^^Scope>, Position<^^Other>, Scope>);
    static_assert(is_refused_v<Made<[] -> Held { return {}; }>, Made<[] -> Clear { return {}; }>, Scope>);
    static_assert(is_refused_v<Applied<HeldTable::template Cell>, Applied<ClearTable::template Cell>, Scope>);
    static_assert(is_refused_v<Counted<4, Held>, Counted<4, Clear>, Scope>);
    using HeldLife = ::foundation::brand::CallLife<int, Held>;
    using ClearLife = ::foundation::brand::CallLife<int, Clear>;
    static_assert(is_refused_v<HeldByBody<HeldLife>, HeldByBody<ClearLife>, Scope>);
    static_assert(LeavesScope<typename HeldTable::Mark, Scope>);
    return true;
}
consteval bool reads_each_place_of_two_scopes() {
    using FirstScope = CRUCIBLE_SCOPE_BRAND;
    using SecondScope = CRUCIBLE_SCOPE_BRAND;
    return reads_each_place_of_a_name<FirstScope, SecondScope>();
}
static_assert(reads_each_place_of_two_scopes());

// Classes that take the type of a member from an argument that does not show it.
template <class Inner>
struct Wrapped {};
struct Plain {
    enum class Mark : unsigned char {
        first
    };
};
template <class Names>
struct Taken {
    typename Names::Held value{};
};
template <class Names>
struct Taken<Wrapped<Names>> {
    typename Names::Held value{};
};
template <class Value>
struct Taken<Value()> {
    Value value{};
};
template <class Value>
struct Taken<Value (*)() noexcept> {
    Value value{};
};
template <class Value>
struct Taken<Value Plain::*> {
    Value value{};
};
template <class Mark>
struct TakenOfMark {
    typename[:std::meta::template_arguments_of(std::meta::parent_of(^^Mark))[0]:] value{};
};

// The gate finds a value of the scope in each of these members (hidden types), and a
// value of a different scope leaves the scope.  The fixtures
// neg_core_bump_arena_scope_gives_a_loan_by_* hold one loan for each kind of argument.
template <class Scope, class Other>
consteval bool reads_behind_hidden_types() {
    using Held = Holder<Scope>;
    using Clear = Holder<Other>;
    struct Names {
        using Held [[maybe_unused]] = Holder<Scope>;
    };
    struct ClearNames {
        using Held [[maybe_unused]] = Holder<Other>;
    };
    static_assert(is_refused_v<Taken<Names>, Taken<ClearNames>, Scope>);
    static_assert(is_refused_v<Taken<Wrapped<Names>>, Taken<Wrapped<ClearNames>>, Scope>);
    static_assert(is_refused_v<Taken<Held()>, Taken<Clear()>, Scope>);
    static_assert(is_refused_v<Taken<Held (*)() noexcept>, Taken<Clear (*)() noexcept>, Scope>);
    static_assert(is_refused_v<Taken<Held Plain::*>, Taken<Clear Plain::*>, Scope>);
    static_assert(
        is_refused_v<TakenOfMark<typename Table<Held>::Mark>, TakenOfMark<typename Table<Clear>::Mark>, Scope>);
    // An argument that hides a type refuses no class by itself: these hold no value of the scope.
    static_assert(LeavesScope<Holder<Names>, Scope>);
    static_assert(LeavesScope<Holder<Held()>, Scope>);
    static_assert(LeavesScope<Holder<typename Table<Held>::Mark>, Scope>);
    return true;
}
consteval bool reads_behind_hidden_types_of_two_scopes() {
    using FirstScope = CRUCIBLE_SCOPE_BRAND;
    using SecondScope = CRUCIBLE_SCOPE_BRAND;
    return reads_behind_hidden_types<FirstScope, SecondScope>();
}
static_assert(reads_behind_hidden_types_of_two_scopes());

// The closed list of the arguments that hide no type, and the kinds that hide one.
static_assert(!can_hide_type_(^^int) && !can_hide_type_(^^double const&) && !can_hide_type_(^^void));
static_assert(!can_hide_type_(^^decltype(nullptr)));
static_assert(!can_hide_type_(^^Plain) && !can_hide_type_(^^Plain::Mark) && !can_hide_type_(^^Plain const* [2]));
static_assert(!can_hide_type_(^^Holder<Holder<Plain>>) && !can_hide_type_(^^Table<int>::Row));
static_assert(!can_hide_type_(^^Counted<4, int>) && !can_hide_type_(^^Counted<Plain::Mark::first, int>));
static_assert(!can_hide_type_(^^Applied<Holder>));
static_assert(can_hide_type_(^^int()) && can_hide_type_(^^int (*)()) && can_hide_type_(^^int Plain::*));
static_assert(can_hide_type_(^^std::meta::info) && can_hide_type_(^^Position<^^int>));
static_assert(can_hide_type_(^^Table<int>::Mark) && can_hide_type_(^^Counted<Table<int>::Mark::first, int>));
static_assert(can_hide_type_(^^Holder<Holder<int()>>) && can_hide_type_(^^Table<int()>::Row));
static_assert(can_hide_type_(^^Applied<Table<int()>::template Cell>));
consteval bool reads_local_types() {
    struct Local {};
    enum class LocalMark : unsigned char {
        first
    };
    auto const closure = [] noexcept {};
    static_assert(can_hide_type_(^^Local) && can_hide_type_(^^LocalMark) && can_hide_type_(^^decltype(closure)));
    static_assert(can_hide_type_(^^Holder<Local>) && can_hide_type_(^^Counted<LocalMark::first, int>));
    return true;
}
static_assert(reads_local_types());

// A class whose name shows no type leaves each scope with no walk.
static_assert(shows_no_type_(^^NamedBrand) && !shows_no_type_(^^Holder<int>) && !shows_no_type_(^^Table<int>::Row));

// The gate of the mint admits a body whose result holds no value of the
// brand, and refuses a result that holds it and a body that can throw.  The
// mint gives the result of an admitted body.  The two fixtures
// neg_scope_mint_result_* show that the return type refuses a result that
// holds the brand when the gate states nothing about it.
using GivesNumber = decltype([](auto) noexcept { return 3; });
using GivesHolder = decltype([]<class Brand>(Brand*) noexcept { return Holder<Brand>{}; });
using GivesCapture =
    decltype([]<class Brand>(Brand*) noexcept { return [held = Holder<Brand>{}] noexcept { return held.raw; }; });
using CanThrow = decltype([](auto) { return 3; });
template <class Scope>
consteval bool gates_bodies() {
    return ScopeBody<GivesNumber, Scope> && !ScopeBody<GivesHolder, Scope> && !ScopeBody<GivesCapture, Scope>
        && !ScopeBody<CanThrow, Scope>;
}
consteval bool gates_bodies_of_a_scope() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    return gates_bodies<Scope>();
}
static_assert(gates_bodies_of_a_scope());
static_assert(mint_probe_scope([](auto) noexcept { return 3; }) == 3);
static_assert(std::is_same_v<decltype(mint_probe_scope([](auto) noexcept { return 4L; })), long>);

}  // namespace detail::scope_mint_checks

}  // namespace foundation::core
