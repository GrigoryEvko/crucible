// A body of the door of the guard of a Locked holds a linear token by value.
// The door calls the body with no consume, so the token would end with the
// body, where no rule reads its end.  The linear twin of the door of the
// guard refuses the body with its reason.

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
using BlockCtx = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<std::uint64_t, CountTag> locked{};
    auto held = ::foundation::permissions::mint_permission_root<HeldTag>();
    auto guard = locked.lock(ctx);
    guard.with([token = std::move(held)](std::uint64_t& count) noexcept { ++count; });
    return 0;
}
