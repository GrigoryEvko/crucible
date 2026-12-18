// The compile-time checks of foundation/alloc/SpanCache.h.

#include <foundation/alloc/SpanCache.h>

namespace foundation::alloc::detail::span_cache_checks {

namespace eff = ::foundation::effects;

// The turns of a take and of a release are 64 times the visits of the longest
// section, 4 * max_held * max_held.
static_assert(SpanCache::section_visits == 4U * SpanCache::max_held * SpanCache::max_held);
static_assert(SpanCache::turns.raw() == 64U * SpanCache::section_visits && SpanCache::turns.raw() == 65536U);

// The counts spin with no bound, so they take a context that owns Div and
// owns neither IO nor Block.
using SpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Div>>;
using ForegroundCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>>;
using IoSpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Div>>;
template <class CtxT>
concept counts_with = requires(SpanCache& cache, CtxT const& ctx) { cache.counts(ctx); };
static_assert(counts_with<SpinnerCtx> && !counts_with<ForegroundCtx> && !counts_with<IoSpinnerCtx>);

}  // namespace foundation::alloc::detail::span_cache_checks
