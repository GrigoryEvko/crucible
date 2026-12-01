// A pool that ends while a share is out aborts with a named diagnostic.
//
// Each guard keeps a Ref of the state of its pool, and the release of the
// guard writes the pool's count.  The rule view-escape refuses a guard used
// after the scope of its pool.  A holder that keeps the guard through a member
// door is a route that the rule does not follow, and the holder can outlive
// the pool.  Without the check in the pool's destructor, the release of the
// guard of the holder writes freed memory.  The attack runs in a child
// process through expect_dies of the Check family, and the test passes only
// when the child ends by SIGABRT with that diagnostic.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

#include <utility>

namespace {

namespace fp = ::foundation::permissions;

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};

// A holder of one share of a pool of the brand Brand, which a member door
// fills.
template <class Brand>
struct ShareHolder {
    ::foundation::core::Option<fp::SharedPermissionGuard<Region, Brand>> share{::foundation::core::none};

    void keep(fp::SharedPermissionPool<Region, Brand>& pool, ::fixy::TestRunnerCtx const& ctx) noexcept {
        share = pool.lend(ctx);
    }
};

void end_pool_while_shared() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto root = fp::mint_permission_root<Region>();
    using Brand = decltype(root)::brand_type;
    using Pool = fp::SharedPermissionPool<Region, Brand>;
    ShareHolder<Brand> holder{};
    // The pool ends at the end of this block, while the holder keeps a share.
    {
        Pool pool{std::move(root)};
        holder.keep(pool, test);
    }
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(test, end_pool_while_shared,
                               ::foundation::core::TextView{"a SharedPermissionPool ended while shares were out"});
    ::fixy::check::pass(test, "test_share_pool_outlived_aborts: refused\n");
    return 0;
}
