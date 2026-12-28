// A spin wait lends its predicate no object that can keep a borrow of a local of
// the predicate.
//
// Violation: the lent object holds a View, and the predicate writes a View of its
// own array through a second name of the object.
//
// Expected diagnostic: the constraint LentArgument of
// foundation/core/CaptureStore.h refuses the call.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
namespace eff = ::foundation::effects;
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    auto const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(::fixy::TestRunnerCtx{eff::testing::test()});
    auto const deadline = ::fixy::time::SpinDeadline::after(nondet, ::fixy::time::SpinBudget{1000});
    Holder outer{};
    static_cast<void>(::fixy::time::spin_until(
        nondet, deadline,
        [](Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
            return true;
        },
        outer));
    return static_cast<int>(outer.note.size());
}
