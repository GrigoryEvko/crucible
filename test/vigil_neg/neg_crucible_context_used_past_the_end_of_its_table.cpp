// Negative compile test.  This file must fail to compile.
//
// A context keeps a Ref of the table of leases that its constructor takes, and
// the guard of each activation holds its lease in that table.  The constructor
// marks the table, so the context holds a loan of it.  Here a Box holds the
// table, and an assignment of the Box ends the table while the context lives.
// The end of the table ends each lease of it, also the lease of the guard.  A
// later use of the context reads the ended table, and the kind stale-borrow of
// the rule view-escape refuses that use.  A remove of a lease through a
// different body ends the process at the end of the lease
// (HeldRegions::end_).

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    ::fixy::Box<crucible::HeldRegions> table = ::fixy::mint_box<crucible::HeldRegions>(test.alloc, test.alloc);
    crucible::CrucibleContext ctx{test.alloc, *table};
    table = ::fixy::mint_box<crucible::HeldRegions>(test.alloc, test.alloc);
    return ctx.is_compiled() ? 1 : 0;
}
