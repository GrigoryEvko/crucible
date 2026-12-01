// Negative-compile test. This file must fail to compile.
//
// with_shared_read gives its body the share for the time of the call.  The
// body below captures by reference an Option of a View, which the caller
// reads after the call, so the body can keep a borrow there past the share.
// The storing twin of the door refuses such a body, and gives its reason
// (StoringBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: a use of the deleted twin, with the reason of a body
// that stores a borrow.

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/permissions/SharedPermission.h>

namespace {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    namespace core = ::foundation::core;
    perm::SharedPermissionPool pool{perm::mint_permission_root<Region>()};
    const ::foundation::effects::ExecCtx<::foundation::effects::Test,
                                         ::foundation::effects::Row<::foundation::effects::Effect::Nondet>>
        pool_ctx{::foundation::effects::testing::test()};
    core::Option<core::View<int const>> kept{core::none};
    [[maybe_unused]] bool ran = perm::with_shared_read(pool_ctx, pool, [&kept](auto) noexcept { kept = core::none; });
    return kept.is_some() ? 0 : 1;
}
