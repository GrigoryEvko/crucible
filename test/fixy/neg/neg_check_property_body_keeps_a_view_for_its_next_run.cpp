// Negative compile test.  This file must fail to compile.
//
// The body of a property is an rvalue that holds a View by value, and its call is not
// const.  property calls it for each run, so a run can store a View of its own input in
// the body, and the next run reads it after the input ended.  property refuses the body
// (RepeatGates of foundation/core/DoorGates.h).

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/core/Region.h>

namespace forge {
// A stand-in for the plan of the test.  The compiler refuses the call, so no
// fixture links, and the stand-in has no body.
template <class T>
T& lvalue() noexcept;
}  // namespace forge

int main() {
    fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    fixy::check::property(ctx, forge::lvalue<fixy::check::PropertyPlan const>(), "a property",
                          fixy::check::RunCount{10},
                          [kept = ::foundation::core::View<int const>{}](fixy::check::Draw& draw) mutable noexcept {
                              bool const is_empty = kept.size() == 0;
                              kept = ::foundation::core::View<int const>{};
                              return draw.boolean() || is_empty;
                          });
    return 0;
}
