// The compile-time checks of crucible/PlanLoad.h.

#include <crucible/PlanLoad.h>

namespace crucible::detail::plan_load_checks {

// A pool at its load has no gap, and one unit more is a gap of that unit.
static_assert(PlanFit{.pool_bytes = 512, .load_bytes = 512}.is_least_pool());
static_assert(PlanFit{.pool_bytes = 512, .load_bytes = 512}.gap_bytes() == 0);
static_assert(!PlanFit{.pool_bytes = 768, .load_bytes = 512}.is_least_pool());
static_assert(PlanFit{.pool_bytes = 768, .load_bytes = 512}.gap_bytes() == 256);

}  // namespace crucible::detail::plan_load_checks
