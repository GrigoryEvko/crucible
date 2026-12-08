// Negative-compile test.  This file must fail to compile.
//
// TraceRing::try_append_pure reads the row of the context of the caller, and
// the gate IsPure asks that the row is empty.  A context whose row holds IO
// and Block, the row that Cipher::record_event asks for, fails the gate.  A
// row that one entry point admits is still refused at this one.
//
// Expected diagnostic: IsPure of the row of the context is not satisfied.

#include <crucible/TraceRing.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>

#include "ring_ends.h"

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::TestRunnerCtx test{eff::testing::test()};
    const crucible::TraceRing::ValidatedEntry e = crucible::test::fixture_entry();
    crucible::test::with_ring_producer([&](crucible::TraceRing::Producer& ring) noexcept {
        (void)crucible::TraceRing::try_append_pure(test.in_row<eff::Row<eff::Effect::IO, eff::Effect::Block>>(), ring,
                                                   e);
    });
    return 0;
}
