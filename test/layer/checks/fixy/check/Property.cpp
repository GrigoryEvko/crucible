// The compile-time checks of fixy/check/Property.h.

#include <fixy/check/Property.h>

#include <fixy/Ctx.h>

#include <cstdint>
#include <type_traits>

namespace property_checks {

using ::fixy::check::ChoiceWords;
using ::fixy::check::Draw;
using ::fixy::check::PropertyContext;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;

// A run count states its number, no number converts to it, and it is no
// aggregate, so no brace list of two numbers builds it.
static_assert(!std::is_default_constructible_v<RunCount>);
static_assert(!std::is_convertible_v<std::uint64_t, RunCount>);
static_assert(std::is_constructible_v<RunCount, std::uint64_t>);
static_assert(!std::is_aggregate_v<RunCount>);
static_assert(RunCount{3}.raw() == 3);
static_assert(RunCount{2} < RunCount{3});

// Only the mint makes a plan, and no copy of bytes builds one.  A test
// passes the plan on by reference or by copy.
static_assert(!std::is_default_constructible_v<PropertyPlan>);
static_assert(!std::is_aggregate_v<PropertyPlan>);
static_assert(!std::is_trivially_copyable_v<PropertyPlan>);
static_assert(!std::is_implicit_lifetime_v<PropertyPlan>);
static_assert(std::is_nothrow_copy_constructible_v<PropertyPlan>);
static_assert(!std::is_copy_assignable_v<PropertyPlan>);

// A Draw has no copy, so no run gives its words two times.
static_assert(!std::is_copy_constructible_v<Draw>);
static_assert(!std::is_copy_assignable_v<Draw>);

// The words of a failed run have one owner, and only the runner makes them.
static_assert(!std::is_copy_constructible_v<ChoiceWords>);
static_assert(!std::is_move_constructible_v<ChoiceWords>);

// Only a context that owns the Test capability and the Alloc capability runs
// a property.
static_assert(PropertyContext<::fixy::TestRunnerCtx>);
static_assert(!PropertyContext<::fixy::HotFgCtx>);

}  // namespace property_checks
