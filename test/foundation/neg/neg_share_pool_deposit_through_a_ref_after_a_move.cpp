// Negative-compile test. This file must fail to compile.
//
// A Ref of a lease reaches the lease after the deposit of its name, and a
// second upgrade comes between the two deposits.  The rule use-after-move
// does not see a use through a second name.  The loan check of the plugin
// reads the Ref as a borrow of the lease, so it refuses the use of the
// borrow after the move of its owner.  The deposit would also refuse the
// lease at run time, because the first deposit took its Identity
// (test_share_pool_spent_lease_aborts).
//
// Expected diagnostic: the use reads a borrow of the lease after a move of
// the lease.

#include <foundation/Linear.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

#include <utility>

namespace {
namespace eff = ::foundation::effects;
using PoolCtxOfFixture = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Nondet>>;

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    PoolCtxOfFixture const ctx{eff::testing::bg()};
    perm::SharedPermissionPool pool{perm::mint_permission_root<Region>()};
    auto lease = pool.try_upgrade(ctx).expect("an idle pool gives its exclusive");
    auto const alias = ::foundation::core::to(lease);
    pool.deposit_exclusive(std::move(lease));
    auto second = pool.try_upgrade(ctx).expect("the pool took its exclusive back");
    pool.deposit_exclusive(std::move(*alias));
    pool.deposit_exclusive(std::move(second));
    return 0;
}
