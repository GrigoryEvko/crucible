// The Permission is the witness that the caller owns what the gate
// protects.  A door of a blocking gate called without one has nothing to
// prove.

#include <fixy/os/SpinLock.h>

namespace eff = foundation::effects;

namespace {
struct GateTag {
    using permission_row = ::foundation::effects::Row<>;
};
using BgLoadCtx =
    eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    BgLoadCtx ctx{eff::testing::bg()};
    fixy::spin::BlockingLock<GateTag, fixy::GateLevel{1}> gate{};
    gate.with(ctx, []() noexcept {});
    return 0;
}
