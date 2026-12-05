// Negative compile test.  This file must fail to compile.
//
// property runs the body of a test and ends the process on a failure, and
// only a test calls it.  A background context owns no Test capability, so
// the concept TestContext of PropertyContext refuses it at the call.
//
// Expected diagnostic: property has no viable candidate, and the note names
// the concept.

#include <fixy/check/Property.h>

namespace eff = foundation::effects;

namespace {
using BgDrainCtx = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
}  // namespace

namespace forge {
// A stand-in for the plan of the test.  The compiler refuses the call, so no
// fixture links, and the stand-in has no body.
template <class T>
T& lvalue() noexcept;
}  // namespace forge

int main() {
    BgDrainCtx const ctx{eff::testing::bg()};
    fixy::check::property(ctx, forge::lvalue<fixy::check::PropertyPlan const>(), "a property",
                          fixy::check::RunCount{10}, [](fixy::check::Draw&) noexcept { return true; });
    return 0;
}
