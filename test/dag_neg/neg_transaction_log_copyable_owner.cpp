// Negative compile test.  This file must fail to compile.
//
// An owner proof that can be copied can be handed to a second thread,
// and then two threads write the one log.  The log refuses such a type
// as its owner.
//
// Expected diagnostic: the OwnerProof constraint is not satisfied.

#include <crucible/Transaction.h>

struct CopyableOwner {};

// A valid key of a region: the fixture has no store, so an id stands in for it.
struct FixtureRegions final {};
using RegionKey = ::fixy::Id<FixtureRegions, std::uint64_t>;

int main() {
    // Naming the specialization is enough: the constraint is checked when
    // the template-id is formed, before any constructor is chosen.
    static_assert(sizeof(crucible::TransactionLog<16, CopyableOwner, RegionKey>) > 0);
    return 0;
}
