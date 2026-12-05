// Negative compile test.  This file must fail to compile.
//
// A body of a property gives true when the property holds, so the shrink can
// replay a failure.  A body that gives no bool has no result to shrink, so
// the concept PropertyBody refuses it at the call.
//
// Expected diagnostic: property has no viable candidate, and the note names
// the concept.

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>

namespace eff = foundation::effects;

namespace forge {
// A stand-in for the plan of the test.  The compiler refuses the call, so no
// fixture links, and the stand-in has no body.
template <class T>
T& lvalue() noexcept;
}  // namespace forge

int main() {
    fixy::TestRunnerCtx const ctx{eff::testing::test()};
    fixy::check::property(ctx, forge::lvalue<fixy::check::PropertyPlan const>(), "a property",
                          fixy::check::RunCount{10},
                          [](fixy::check::Draw& draw) noexcept { static_cast<void>(draw.word()); });
    return 0;
}
