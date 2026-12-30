// The compile-time checks of crucible/Vigil.h.

#include <crucible/Vigil.h>
#include <foundation/core/EndOrder.h>
#include <foundation/core/LendTable.h>

namespace crucible {

// Each reason of a refused persist has a text of its own.
static_assert(vigil_persist_refusal_text(VigilPersistRefusal::no_store).size() != 0
              && vigil_persist_refusal_text(VigilPersistRefusal::no_region).size() != 0
              && vigil_persist_refusal_text(VigilPersistRefusal::no_store)
                     != vigil_persist_refusal_text(VigilPersistRefusal::no_region));

// bg_ joins the pipeline thread before each member that the thread uses ends.
static_assert(::foundation::core::check_end_order<Vigil>());

// A scoped view must not outlive the scope that minted it, so no field of
// Vigil, transitively, is allowed to be one.
static_assert(::fixy::no_scoped_view_field_check<Vigil>());

// The region callback of a Vigil binds the address of the Vigil, and bg_
// borrows that callback.  A copy or a move would leave the two behind, so a
// Vigil has no copy and no move.
static_assert(!__is_constructible(Vigil, Vigil const&) && !__is_constructible(Vigil, Vigil&&));
static_assert(!__is_assignable(Vigil&, Vigil const&) && !__is_assignable(Vigil&, Vigil&&));

// The holders of a Vigil: the alignment walk, the replay context, the region
// that the producer took last, and each entry of the region cache.  Each holds
// at most one lease of the table, and the table has one slot more for the new
// lease of a holder before it ends its old lease.
static_assert(HeldRegions::HOLDERS == 3 + RegionCache::CAP);
static_assert(HeldRegions::CAP == HeldRegions::HOLDERS + 1);

// A holder ends its lease only through the table, so it has no copy, no move
// and no assignment, and the test of its lease reads one word of its key.
static_assert(!__is_constructible(HeldRegions::Holder, HeldRegions::Holder const&)
              && !__is_constructible(HeldRegions::Holder, HeldRegions::Holder&&));
static_assert(!__is_assignable(HeldRegions::Holder&, HeldRegions::Holder const&)
              && !__is_assignable(HeldRegions::Holder&, HeldRegions::Holder&&));
static_assert(sizeof(HeldRegions::Holder) == 16);

// The lend row of the Vigil (foundation/core/LendTable.h).  The Vigil gives a
// reference to its context and to its region cache out of a call, and the
// address of a slot, beside dispatch_op, rollback and load, which end a lease
// or the pool of the context, and the arena of a load.  It lends its newest
// region only to the body of with_active_region.  So the row is open, and the
// kind stale-borrow of the plugin holds the route.
template <class Owner>
concept GivesVigilParts = requires(Owner const& vigil) {
    vigil.context();
    vigil.region_cache();
};
template <class Owner>
concept EndsVigilLease = requires(Owner& vigil) { vigil.rollback(); };
static_assert(!::foundation::core::GivesBorrowOut<Vigil> && GivesVigilParts<Vigil> && EndsVigilLease<Vigil>);
static_assert(::foundation::core::holds_row<Vigil>(::foundation::core::LendClass::gives_out,
                                                   ::foundation::core::StorageMark::bare,
                                                   ::foundation::core::LendStep::flow_kind,
                                                   ::foundation::core::LendRule::open));

}  // namespace crucible
