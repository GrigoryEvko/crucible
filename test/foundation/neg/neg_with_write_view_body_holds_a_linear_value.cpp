// Negative-compile test. This file must fail to compile.
//
// with_write_view calls its body with no consume of the captures of the
// body.  A body that holds a linear value by value would end that value with
// no door, after the call.  The linear twin of the door refuses such a body,
// and gives its reason (LinearBody of foundation/core/DoorGates.h).

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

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
    namespace fp = ::foundation::permissions;
    auto token = fp::mint_permission_root<Region>();
    auto kept = fp::mint_permission_root<Kept>();
    [[maybe_unused]] auto back =
        fp::with_write_view(::foundation::effects::testing::foreground(), std::move(token),
                            [held = std::move(kept)](auto const& /*view*/, auto const& /*ctx*/) noexcept {});
    return 0;
}
