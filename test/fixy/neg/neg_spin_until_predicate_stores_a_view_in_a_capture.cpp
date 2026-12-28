// A predicate of a spin wait stores no borrow outside its call.
//
// Violation: the predicate captures a View of the caller by reference, and it
// writes a View of its own array through a second name of the object.
//
// Expected diagnostic: the store twin of the spin names StoresNoBorrowOutside of
// foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
namespace eff = ::foundation::effects;
}  // namespace

int main() {
    auto const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(::fixy::TestRunnerCtx{eff::testing::test()});
    auto const deadline = ::fixy::time::SpinDeadline::after(nondet, ::fixy::time::SpinBudget{1000});
    ::foundation::core::View<int const> outer{};
    static_cast<void>(::fixy::time::spin_until(nondet, deadline, [&outer]() noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        ::foundation::core::View<int const>& second = outer;
        second = local.view();
        return true;
    }));
    return static_cast<int>(outer.size());
}
