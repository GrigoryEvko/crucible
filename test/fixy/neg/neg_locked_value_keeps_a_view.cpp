// The door of a lock lends no value that can keep a borrow of a local of the
// body.
//
// Violation: the value holds a View, so the body could leave a View of its own
// array there, and a later holder of the lock would read it.  The door reads only
// the types, so this body writes nothing.
//
// Expected diagnostic: LockBody of foundation/Locked.h refuses the call, and it
// names LentElement of foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <foundation/Locked.h>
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
    auto const ctx = ::fixy::TestRunnerCtx{eff::testing::test()}
                         .in_row<eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::Div>>();
    value.with(ctx, [](Holder&) noexcept {});
    return 0;
}
