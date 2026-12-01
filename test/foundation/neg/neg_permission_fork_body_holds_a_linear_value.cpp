// Negative-compile test. This file must fail to compile.
//
// The inline fork owns a copy of each body and calls it with no consume of
// its captures.  A body that holds a linear value by value would end that
// value with no door, when the copy ends after the join.  The body below
// gives a value, so the fork lends its child through the borrow door with no
// gate of its own.  The linear twin of the fork refuses such a body, and
// gives its reason (LinearBody of foundation/core/DoorGates.h).

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <utility>

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Kept {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    namespace fp = ::foundation::permissions;
    auto whole = fp::mint_permission_root<Whole>();
    auto kept = fp::mint_permission_root<Kept>();
    [[maybe_unused]] auto rebuilt = fp::mint_permission_fork_inline<Left, Right>(
        ::foundation::effects::testing::foreground(), std::move(whole),
        [held = std::move(kept)](auto const& /*left_view*/, auto const& /*ctx*/) noexcept { return 1; },
        [](auto const& /*right_view*/, auto const& /*ctx*/) noexcept { return 2; });
    return 0;
}
