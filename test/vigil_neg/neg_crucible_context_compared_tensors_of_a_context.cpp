// Negative-compile test.  This file must fail to compile.
//
// The proof that a replay compares its tensors holds while a region replays.  A context that
// computes also records, and it compares nothing then.  So the mint takes no context, and the
// scope of the kernels, which lives only while a region replays, is its one source.
//
// Expected diagnostic: a context does not satisfy ComparingScope.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext const context{test.alloc, held, crucible::ReplayUse::compute};
    auto const compared = crucible::mint_compared_tensors(context);
    static_cast<void>(compared);
    return 0;
}
