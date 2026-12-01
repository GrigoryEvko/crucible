// Negative compile test.  This file must fail to compile.
//
// Lazy::get_or_init runs its argument at most one time, and a call that loses
// runs none.  No call consumes the argument, so a token that it holds by
// value would end with it after the call, where no rule reads it.  The linear
// twin of get_or_init refuses the argument with its reason at the call
// (LinearBody of foundation/core/DoorGates.h).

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
    ::fixy::handle::Lazy<int> lazy{};
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    static_cast<void>(lazy.get_or_init(test, [held = std::move(spent)]() noexcept { return 3; }));
    return 0;
}
