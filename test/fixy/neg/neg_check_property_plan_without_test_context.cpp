// Negative compile test.  This file must fail to compile.
//
// mint_property_plan reads the flags of a test process and writes the plan
// line to standard error, and only a test mints a plan.  A background
// context owns no Test capability, so the concept TestContext refuses it at
// the call.
//
// Expected diagnostic: mint_property_plan has no viable candidate, and the
// note names the concept.

#include <fixy/check/Property.h>

namespace eff = foundation::effects;

namespace {
using BgDrainCtx = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
}  // namespace

int main() {
    BgDrainCtx const ctx{eff::testing::bg()};
    fixy::check::PropertyPlan const plan =
        fixy::check::mint_property_plan(ctx, ::foundation::core::View<::foundation::core::TextView const>{});
    return static_cast<int>(plan.scale());
}
