// A cold init context owns IO and no Div.  The spin gate refuses a context
// that could make a system call inside a section that another thread spins
// on, and a context that owns no Div cannot spin at all.  The clause of the
// door names the rule of the strategy.

#include <fixy/Ctx.h>
#include <fixy/os/SpinLock.h>
#include <foundation/permissions/Permission.h>

namespace {
struct GateTag {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    fixy::ColdInitCtx ctx{foundation::effects::testing::init()};
    fixy::spin::SpinLock<GateTag, fixy::GateLevel{1}> gate{};
    auto proof = foundation::permissions::mint_permission_root<GateTag>();
    gate.with(ctx, proof, []() noexcept {});
    return 0;
}
