// The compile-time checks of crucible/Vigil.h.

#include <crucible/Vigil.h>

namespace crucible {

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

}  // namespace crucible
