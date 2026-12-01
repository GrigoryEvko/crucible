// Negative-compile test. This file must fail to compile.
//
// with_shared_read calls its body with no consume of the captures of the
// body.  A body that holds a linear value by value would end that value with
// no door, after the call.  The linear twin of the door refuses such a body,
// and gives its reason (LinearBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: a use of the deleted twin, with the reason of a linear
// body.

#include <foundation/permissions/SharedPermission.h>

#include <utility>

namespace {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct Kept {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    perm::SharedPermissionPool pool{perm::mint_permission_root<Region>()};
    const ::foundation::effects::ExecCtx<::foundation::effects::Test,
                                         ::foundation::effects::Row<::foundation::effects::Effect::Nondet>>
        pool_ctx{::foundation::effects::testing::test()};
    auto kept = perm::mint_permission_root<Kept>();
    [[maybe_unused]] auto result =
        perm::with_shared_read(pool_ctx, pool, [held = std::move(kept)](auto) noexcept { return 7; });
    return 0;
}
