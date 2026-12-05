// Negative compile test.  This file must fail to compile.
//
// oracle compares a family operation with its model and ends the process on
// a difference, and only a test calls it.  A background context owns no Test
// capability, so the concept TestContext of PropertyContext refuses it at
// the call.
//
// Expected diagnostic: oracle has no viable candidate, and the note names the
// concept.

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
    fixy::check::oracle(
        ctx, forge::lvalue<fixy::check::PropertyPlan const>(), "an oracle", fixy::check::RunCount{10},
        [](fixy::check::Draw& draw) noexcept { return draw.integer<int>(0, 9); },
        [](int const& value) noexcept { return value; }, [](int const& value) noexcept { return value; });
    return 0;
}
