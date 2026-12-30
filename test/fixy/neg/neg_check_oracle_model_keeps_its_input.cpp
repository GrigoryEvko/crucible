// Negative compile test.  This file must fail to compile.
//
// The model of an oracle captures by reference an Option of a Ref to its input, which the
// next run and the caller can read.  The input of a run ends with the run.  oracle refuses
// a generate, a family or a model that can store a borrow outside its call
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace {
struct InputBrand final {};
}  // namespace

namespace forge {
// A stand-in for the plan of the test.  The compiler refuses the call, so no
// fixture links, and the stand-in has no body.
template <class T>
T& lvalue() noexcept;
}  // namespace forge

int main() {
    fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    ::foundation::core::Option<::foundation::core::Ref<int const, InputBrand>> kept{::foundation::core::none};
    fixy::check::oracle(
        ctx, forge::lvalue<fixy::check::PropertyPlan const>(), "an oracle", fixy::check::RunCount{10},
        [](fixy::check::Draw& draw) noexcept { return draw.integer(0, 9); },
        [](int const& input) noexcept { return input > 4; },
        [&kept](int const& input) noexcept { return input > 4 && kept.is_none(); });
    return 0;
}
