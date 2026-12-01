// Negative compile test.  This file must fail to compile.
//
// Once::call runs its argument at most one time, and a call that loses runs
// none.  No call consumes the argument, so a token that it holds by value
// would end with it after the call, where no rule reads it.  The linear twin
// of call refuses the argument with its reason at the call (LinearBody of
// foundation/core/DoorGates.h).

#include <fixy/Ctx.h>
#include <fixy/handle/Once.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::handle::Once once{};
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    once.call(test, [held = std::move(spent)]() noexcept {});
    return 0;
}
