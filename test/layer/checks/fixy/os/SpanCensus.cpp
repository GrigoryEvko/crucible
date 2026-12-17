// The compile-time checks of fixy/os/SpanCensus.h.

#include <fixy/os/SpanCensus.h>

#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>

namespace fixy::pages::detail::span_census_self_test {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

// Only a context that owns Test states a census.
static_assert(CtxStatesCensus<::fixy::TestRunnerCtx>);
static_assert(!CtxStatesCensus<eff::Ctx<eff::ctx_cap::Fg, eff::Row<>>>);
static_assert(!CtxStatesCensus<int>);

// The key of a stated census has no public constructor, and a kept key does
// not copy into a call.
static_assert(!std::is_default_constructible_v<os::StatedCensusKey>);
static_assert(!std::is_copy_constructible_v<os::StatedCensusKey>);
static_assert(!std::is_copy_assignable_v<os::StatedCensusKey>);

// The door holds no object.
static_assert(!std::is_default_constructible_v<os::StatedCensusDoor>);

}  // namespace fixy::pages::detail::span_census_self_test
