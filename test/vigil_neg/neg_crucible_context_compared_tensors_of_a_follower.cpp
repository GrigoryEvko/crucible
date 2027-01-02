// Negative-compile test.  This file must fail to compile.
//
// A context that only follows the front end compares no result, and with_compiled lends its scope
// for each context.  So the mint of the proof takes the scope of the kernels alone, which only a
// context that computes lends.
//
// Expected diagnostic: a compiled scope does not satisfy ComparingScope.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext follower{test.alloc, held};
    static_cast<void>(follower.with_compiled([](crucible::CompiledScope& scope) noexcept {
        auto const compared = crucible::mint_compared_tensors(scope);
        static_cast<void>(compared);
    }));
    return 0;
}
