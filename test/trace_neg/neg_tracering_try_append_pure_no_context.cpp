// Negative-compile test.  This file must fail to compile.
//
// A caller that holds the context of a test runner, whose row holds Alloc,
// IO and Block, calls TraceRing::try_append_pure and names no row.  A gate
// whose row has a default admits such a caller, because the default row is
// empty whatever the row of the caller is.  The gate takes its row from the
// context, and no form with no context exists.
//
// Expected diagnostic: no try_append_pure takes an entry alone.

#include <crucible/TraceRing.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>

#include "ring_ends.h"

namespace eff = ::foundation::effects;

namespace {

void append_from_an_allocating_caller(::fixy::TestRunnerCtx const&) {
    const crucible::TraceRing::ValidatedEntry e = crucible::test::fixture_entry();
    crucible::test::with_ring_producer(
        [e](crucible::TraceRing::Producer& ring) noexcept { (void)crucible::TraceRing::try_append_pure(ring, e); });
}

}  // namespace

int main() {
    const ::fixy::TestRunnerCtx test{eff::testing::test()};
    append_from_an_allocating_caller(test);
    return 0;
}
