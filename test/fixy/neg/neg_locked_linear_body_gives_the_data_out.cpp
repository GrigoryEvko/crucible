// A body of the door of a Locked holds a linear token by value and gives back
// the reference to the data.  The body has two faults, and one twin gives
// the refusal: the linear twin, because the result twin states that the body
// holds no linear value.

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
    std::uint64_t& escaped =
        locked.with(ctx, [token = std::move(held)](std::uint64_t& count) noexcept -> std::uint64_t& { return count; });
    return static_cast<int>(escaped);
}
