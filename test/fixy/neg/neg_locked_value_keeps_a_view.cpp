// The door of a lock lends no value that can keep a borrow of a local of the
// body.
//
// Violation: the value holds a View, and the body writes a View of its own array
// through a second name of the value.  A later holder of the lock reads it.
//
// Expected diagnostic: LockBody of foundation/Locked.h refuses the call, and it
// names LentElement of foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <foundation/Locked.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
namespace eff = ::foundation::effects;
}  // namespace

int main() {
    ::foundation::Locked<Holder> value{};
    auto const ctx =
        ::fixy::TestRunnerCtx{eff::testing::test()}.in_row<eff::Row<eff::Effect::Test, eff::Effect::Div>>();
    value.with(ctx, [](Holder& held) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        Holder& second = held;
        second.note = local.view();
    });
    return 0;
}
