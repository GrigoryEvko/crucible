// Negative compile test.  This file must fail to compile.
//
// property calls its body for each run with no consume, so a token that the
// body holds by value would end with the body after the runs, where no rule
// reads it.  The linear twin of property refuses the body with its reason at
// the call (LinearBody of foundation/core/DoorGates.h).

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    fixy::check::property(ctx, 1, 10, [held = std::move(spent)](fixy::check::Draw&) noexcept { return true; });
    return 0;
}
