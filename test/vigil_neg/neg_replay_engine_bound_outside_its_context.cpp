// Negative-compile test.  This file must fail to compile.
//
// The test door of a context gives its engine.  A test that binds that engine to
// a pool or a holder of its own could end the pool, or the lease of the region,
// while the engine still reads them.  So only the context binds its engine, to
// its own pool and to the region of the lease of its own guard.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext ctx{test.alloc, held};
    crucible::HeldRegions::Holder guard{};
    crucible::PoolAllocator pool;
    ctx.engine(test).init_(held, guard, pool);
    return 0;
}
