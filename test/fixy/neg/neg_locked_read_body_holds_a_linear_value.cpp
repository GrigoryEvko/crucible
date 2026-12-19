// A body of the read door of a const Locked holds a linear token by value.
// The door calls the body with no consume, so the token would end with the
// body, where no rule reads its end.  The linear twin of the read door
// refuses the body with its reason.

#include <fixy/os/SpinLock.h>

#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace eff = ::foundation::effects;

namespace {

struct CountTag final {};
struct HeldTag final {
    using permission_row = eff::Row<>;
};
using BlockCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<std::uint64_t, CountTag, ::fixy::GateLevel{1}> locked{};
    auto held = ::foundation::permissions::mint_permission_root<HeldTag>();
    std::as_const(locked).with(
        ctx, [token = std::move(held)](std::uint64_t const& count) noexcept { static_cast<void>(count); });
    return 0;
}
