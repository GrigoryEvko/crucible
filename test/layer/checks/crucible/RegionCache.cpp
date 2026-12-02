// The compile-time checks of crucible/RegionCache.h.

#include <crucible/RegionCache.h>
#include <foundation/core/LendTable.h>

namespace crucible::detail::region_cache_checks {

// The lend row of the region cache (foundation/core/LendTable.h).  The cache
// lends the region of an entry only to the body of with_region, and no public
// door of it gives a link (the read of a region of crucible/HeldRegions.h).
// The store gate of the body refuses a body that captures the table of the
// leases by a mutable reference, so no body ends the lease of the entry that
// it reads: the step is capture_gate.
template <class Cache>
concept LendsEntryToBody = requires(Cache const& cache, HeldRegions const& held, RegionCache::Slot slot) {
    cache.with_region(held, slot, [](RegionNode const&) noexcept {});
};
template <class Cache>
concept GivesEntryLink =
    requires(Cache const& cache, HeldRegions const& held, RegionCache::Slot slot) { cache.region_of(held, slot); };
static_assert(!::foundation::core::GivesBorrowOut<RegionCache> && LendsEntryToBody<RegionCache>
              && !GivesEntryLink<RegionCache>);
static_assert(::foundation::core::holds_row<RegionCache>(::foundation::core::LendClass::lends_in_body,
                                                         ::foundation::core::StorageMark::bare,
                                                         ::foundation::core::LendStep::capture_gate,
                                                         ::foundation::core::LendRule::agrees));

}  // namespace crucible::detail::region_cache_checks
