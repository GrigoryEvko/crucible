// A body of the door of the guard of a Locked gives back the reference to the
// data that the guard lent it.  The caller would read the data after the
// guard gives the lock back.  The result twin of the door of the guard
// refuses the body with its reason.

#include <fixy/os/SpinLock.h>

#include <foundation/effects/Effect.h>

#include <cstdint>

namespace eff = ::foundation::effects;

namespace {

struct CountTag final {};
using BlockCtx = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<std::uint64_t, CountTag> locked{};
    auto guard = locked.lock(ctx);
    std::uint64_t& escaped = guard.with([](std::uint64_t& count) noexcept -> std::uint64_t& { return count; });
    return static_cast<int>(escaped);
}
