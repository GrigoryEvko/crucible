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

namespace forge {
// A stand-in for the plan of the test.  The compiler refuses the call, so no
// fixture links, and the stand-in has no body.
template <class T>
T& lvalue() noexcept;
}  // namespace forge

int main() {
    fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    fixy::check::property(ctx, forge::lvalue<fixy::check::PropertyPlan const>(), "a property",
                          fixy::check::RunCount{10},
                          [held = std::move(spent)](fixy::check::Draw&) noexcept { return true; });
    return 0;
}
