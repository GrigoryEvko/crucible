// Negative-compile test. This file must fail to compile.
//
// A holder gets a share of a pool through a member door, and the pool ends
// before the holder.  The destructor of the share writes the count of the pool,
// so the end of the scope of the holder is a use of the pool.  The kind
// stale-borrow of the rule view-escape refuses it at the holder.  The function
// names the holder only before the end of the pool.

#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

#include <utility>

namespace {

namespace fp = ::foundation::permissions;

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};

template <class Brand>
struct ShareHolder {
    ::foundation::core::Option<fp::SharedPermissionGuard<Region, Brand>> share{::foundation::core::none};

    void keep(fp::SharedPermissionPool<Region, Brand>& pool) noexcept {
        share = pool.lend(::foundation::effects::testing::test().nondet);
    }
};

}  // namespace

int main() {
    auto root = fp::mint_permission_root<Region>();
    using Brand = decltype(root)::brand_type;
    ShareHolder<Brand> holder{};
    {
        fp::SharedPermissionPool<Region, Brand> pool{std::move(root)};
        holder.keep(pool);
    }
    return 0;
}
