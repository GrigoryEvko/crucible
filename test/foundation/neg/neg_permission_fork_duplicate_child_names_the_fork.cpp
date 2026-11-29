// Negative-compile test. This file must fail to compile.
//
// A split that lists one child tag two times would hand two bodies a token
// for the same region.  The members of the tags below state exactly
// that, so the fork's door admits the call, and the fork's own check
// refuses it inside the body.  Its message names the arm, so a reader
// sees the fork and not only the split under it.
//
// The split also refuses duplicate tags.  Without the fork's own check
// only the split's message would remain, which names no fork, so the
// regexes below tell the two apart.

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <type_traits>
#include <utility>

namespace {
struct Half;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Half, Half>;
};
struct Half {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};

using FgCtx = ::foundation::effects::detail::ctx_witnesses::FgWitness;
}  // namespace

int main() {
    auto whole = ::foundation::permissions::mint_permission_root<Whole>();
    [[maybe_unused]] auto rebuilt = ::foundation::permissions::mint_permission_fork_inline<Half, Half>(
        ::foundation::effects::testing::foreground(), std::move(whole),
        [](auto const& /*first_view*/, FgCtx const&) noexcept {},
        [](auto const& /*second_view*/, FgCtx const&) noexcept {});
    return 0;
}
