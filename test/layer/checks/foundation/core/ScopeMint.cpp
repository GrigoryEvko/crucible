// The compile-time checks of foundation/core/ScopeMint.h.

#include <foundation/core/ScopeMint.h>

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
