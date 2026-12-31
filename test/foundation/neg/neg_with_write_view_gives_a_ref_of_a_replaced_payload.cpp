// Negative compile test.  This file must fail to compile.
//
// A body of with_write_view can give a loan of an object of the process back, which
// ref_of_static proves.  The Option below is such an object, but its payload is not: the
// next replace ends the payload while the caller holds the Ref.  as_ref gives that Ref a
// fresh brand, so the door refuses the body.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <utility>

namespace {

namespace fc = ::foundation::core;
namespace fp = ::foundation::permissions;

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};

constinit fc::Option<int> current_limit{};

}  // namespace

int main() {
    auto body = [](auto const& /*view*/, auto const& /*ctx*/) noexcept { return fc::as_ref(current_limit); };
    auto [limit, back] = fp::with_write_view(::foundation::effects::testing::foreground(),
                                             fp::mint_permission_root<Region>(), std::move(body));
    ::foundation::linear::drop(std::move(back));
    return limit.is_none() ? 0 : 1;
}
