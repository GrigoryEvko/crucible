// Negative compile test.  This file must fail to compile.
//
// A guard of a share is kept in an Option of an outer scope, and its pool ends
// at the end of an inner scope.  The end of the guard would then write the
// count of a dead pool.  The guard holds a Ref of the state of its pool, so the
// kind stale-borrow of the rule view-escape refuses the read of the Option
// after the end of the scope of the pool.
//
// Expected diagnostic: this use reads a borrow of pool in kept after the end
// of the scope of pool.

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

[[maybe_unused]] bool guard_past_the_scope_of_its_pool() noexcept {
    ::foundation::core::Option<Guard> kept{::foundation::core::none};
    {
        Pool pool{region_root()};
        kept = pool.lend(::foundation::effects::testing::test().nondet);
    }
    return kept.is_some();
}

}  // namespace

int main() { return 0; }
