// Negative compile test.  This file must fail to compile.
//
// oracle calls its generate, its family and its model for each run with no
// consume, so a token that the generate holds by value would end with it
// after the runs, where no rule reads it.  The linear twin of oracle refuses
// it with its reason at the call (LinearBody of foundation/core/DoorGates.h).

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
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
    fixy::check::oracle(
        ctx, forge::lvalue<fixy::check::PropertyPlan const>(), "an oracle", fixy::check::RunCount{10},
        [held = std::move(spent)](fixy::check::Draw& draw) noexcept { return draw.word(); },
        [](std::uint64_t const& word) noexcept { return word; },
        [](std::uint64_t const& word) noexcept { return word; });
    return 0;
}
