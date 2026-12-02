// The compile-time checks of crucible/HeldRegions.h.

#include <crucible/HeldRegions.h>
#include <foundation/core/LendTable.h>

namespace crucible::detail::held_regions_checks {

// The lend row of the table of leases (foundation/core/LendTable.h).  The table
// lends the region of a lease only to the body of with_region, and no public
// door of it gives a link (the read of a region).  The store gate of the body
// refuses a body that captures the table by a mutable reference, so no body
// ends the lease of the region that it reads: the step is capture_gate.
template <class Table>
concept LendsRegionToBody = requires(Table const& table, HeldRegions::Holder const& holder) {
    table.with_region(holder, [](RegionNode const&) noexcept {});
};
template <class Table>
concept GivesRegionLink = requires(Table const& table, HeldRegions::Holder const& holder) { table.region_of(holder); };
static_assert(!::foundation::core::GivesBorrowOut<HeldRegions> && LendsRegionToBody<HeldRegions>
              && !GivesRegionLink<HeldRegions>);
static_assert(::foundation::core::holds_row<HeldRegions>(::foundation::core::LendClass::lends_in_body,
                                                         ::foundation::core::StorageMark::bare,
                                                         ::foundation::core::LendStep::capture_gate,
                                                         ::foundation::core::LendRule::agrees));

}  // namespace crucible::detail::held_regions_checks
