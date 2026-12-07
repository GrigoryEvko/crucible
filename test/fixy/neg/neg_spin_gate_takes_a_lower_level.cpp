// A body of a gate of level 2 takes a gate of level 1.  The held context of
// the body holds level 2, so the door of the gate of level 1 gives the order
// refusal (design note 8 of fixy/os/SpinLock.h).

#include <fixy/os/SpinLock.h>
#include <foundation/permissions/Permission.h>

namespace eff = foundation::effects;

namespace {
struct LowTag {
    using permission_row = ::foundation::effects::Row<>;
};
struct HighTag {
    using permission_row = ::foundation::effects::Row<>;
};
using SpinnerCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Div>>;
}  // namespace

int main() {
    SpinnerCtx ctx{eff::testing::test()};
    fixy::spin::SpinLock<LowTag, fixy::GateLevel{1}> low{};
    fixy::spin::SpinLock<HighTag, fixy::GateLevel{2}> high{};
    auto high_proof = foundation::permissions::mint_permission_root<HighTag>();
    // The body mints its proof: a capture of a proof by a reference that is
    // not const is refused at each body gate.
    high.with(ctx, high_proof, [&low](auto const& held) noexcept {
        auto low_proof = foundation::permissions::mint_permission_root<LowTag>();
        low.with(held, low_proof, []() noexcept {});
    });
    return 0;
}
