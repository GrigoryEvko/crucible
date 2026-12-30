// Negative compile test.  This file must fail to compile.
//
// The body of a property captures by reference an Option of a Ref to a Draw, which the
// next run and the caller can read.  Each run has a Draw of its own, so a kept one ended
// with its run.  property refuses a body that can store a borrow outside its call
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace {
struct DrawBrand final {};
}  // namespace

namespace forge {
// A stand-in for the plan of the test.  The compiler refuses the call, so no
// fixture links, and the stand-in has no body.
template <class T>
T& lvalue() noexcept;
}  // namespace forge

int main() {
    fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    ::foundation::core::Option<::foundation::core::Ref<fixy::check::Draw, DrawBrand>> kept{::foundation::core::none};
    fixy::check::property(ctx, forge::lvalue<fixy::check::PropertyPlan const>(), "a property",
                          fixy::check::RunCount{10},
                          [&kept](fixy::check::Draw& draw) noexcept { return draw.boolean() || kept.is_none(); });
    return 0;
}
