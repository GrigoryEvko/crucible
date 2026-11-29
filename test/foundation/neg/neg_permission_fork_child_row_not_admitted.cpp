// Negative-compile test. This file must fail to compile.
//
// Each body holds its child's token under the caller's context, so the
// context must admit the row of every child.  Here the parent is pure
// and one child does IO, and the foreground context admits no IO.  The
// fit concept of the inline arm refuses the call at its door and names
// the children's check.
//
// Without that conjunct the call passes the door and fails later, inside
// the body, at the split.  That failure names no fork, so the regexes
// below tell the two apart.

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <type_traits>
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
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
    using permission_parent = Whole;
};

using FgCtx = ::foundation::effects::detail::ctx_witnesses::FgWitness;
}  // namespace

int main() {
    auto whole = ::foundation::permissions::mint_permission_root<Whole>();
    [[maybe_unused]] auto rebuilt = ::foundation::permissions::mint_permission_fork_inline<Left, Right>(
        ::foundation::effects::testing::foreground(), std::move(whole),
        [](auto const& /*left_view*/, FgCtx const&) noexcept {},
        [](auto const& /*right_view*/, FgCtx const&) noexcept {});
    return 0;
}
