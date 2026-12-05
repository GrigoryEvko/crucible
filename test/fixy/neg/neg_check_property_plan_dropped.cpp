// Negative compile test.  This file must fail to compile.
//
// A plan sets the seed and the scale of each property of the test.  A call
// that drops the plan reads the flags and runs no property under them, so a
// search that gives the flags searches nothing.  The mint is nodiscard, and
// the warning is an error.
//
// Expected diagnostic: the return value of mint_property_plan is ignored.

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>

namespace eff = foundation::effects;

int main() {
    fixy::TestRunnerCtx const ctx{eff::testing::test()};
    fixy::check::mint_property_plan(ctx, ::foundation::core::View<::foundation::core::TextView const>{});
    return 0;
}
