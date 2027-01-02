// Negative-compile test.  This file must fail to compile.
//
// A body of with_kernels that captures its context could deactivate it, and the deactivation
// would end the pool and the engine that the scope lends.
//
// Expected diagnostic: the overload of with_kernels for such a body is deleted.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext ctx{test.alloc, held, crucible::ReplayUse::compute};
    static_cast<void>(ctx.with_kernels([&ctx](crucible::KernelScope& kernels) noexcept {
        static_cast<void>(kernels);
        ctx.deactivate();
    }));
    return 0;
}
