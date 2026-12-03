// The Permission is the witness that the caller owns what the gate
// protects.  A door of a gate called without one has nothing to prove.

#include <fixy/os/SpinLock.h>

namespace eff = foundation::effects;

namespace {
struct GateTag {
    using permission_row = ::foundation::effects::Row<>;
};
using SpinnerCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Div>>;
}  // namespace

int main() {
    SpinnerCtx ctx{eff::testing::test()};
    fixy::spin::SpinLock<GateTag, fixy::GateLevel{1}> gate{};
    gate.with(ctx, []() noexcept {});
    return 0;
}
