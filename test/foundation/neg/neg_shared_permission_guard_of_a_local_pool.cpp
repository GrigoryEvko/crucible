// Negative compile test.  This file must fail to compile.
//
// A function gives back the guard of a share of a pool that is a local of its
// frame.  The end of the guard in the caller would then write the count of a
// dead pool.  The guard holds a Ref of the state of its pool, so the rule
// view-escape refuses the return.
//
// Expected diagnostic: this function gives back a borrow of the local pool.

#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

namespace fp = ::foundation::permissions;

namespace {

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};

auto region_root() noexcept { return fp::mint_permission_root<Region>(); }
using Brand = typename decltype(region_root())::brand_type;
using Pool = fp::SharedPermissionPool<Region, Brand>;
using Guard = fp::SharedPermissionGuard<Region, Brand>;

[[maybe_unused]] ::foundation::core::Option<Guard> guard_of_a_local_pool() noexcept {
    Pool pool{region_root()};
    return pool.lend(::foundation::effects::testing::test().nondet);
}

}  // namespace

int main() { return 0; }
