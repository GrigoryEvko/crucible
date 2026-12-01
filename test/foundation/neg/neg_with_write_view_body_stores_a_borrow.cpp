// Negative-compile test. This file must fail to compile.
//
// with_write_view lends the view of its token to the body for the time of
// the call.  The body below captures by reference an Option of a View, which
// the caller reads after the call, so the body can keep a borrow there past
// the frame of the door.  The storing twin of the door refuses such a body,
// and gives its reason (StoringBody of foundation/core/DoorGates.h).

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <utility>

namespace {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    namespace fp = ::foundation::permissions;
    namespace core = ::foundation::core;
    auto token = fp::mint_permission_root<Region>();
    core::Option<core::View<int const>> kept{core::none};
    [[maybe_unused]] auto back =
        fp::with_write_view(::foundation::effects::testing::foreground(), std::move(token),
                            [&kept](auto const& /*view*/, auto const& /*ctx*/) noexcept { kept = core::none; });
    return kept.is_some() ? 0 : 1;
}
