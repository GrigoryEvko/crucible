// A body that holds a lock of level 2 takes a lock of level 1.  A thread that
// holds the lock of level 1 and takes the lock of level 2 in the right order
// would wait on this thread, and this thread on it: a deadlock.  The held
// context of the body holds level 2, so the door of the lock of level 1
// gives the order refusal (design note 8 of fixy/os/SpinLock.h).

#include <fixy/os/SpinLock.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace eff = ::foundation::effects;

namespace {
struct LowTag final {};
struct HighTag final {};
using BlockCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<std::uint64_t, LowTag, ::fixy::GateLevel{1}> low{};
    ::fixy::spin::BlockingLocked<std::uint64_t, HighTag, ::fixy::GateLevel{2}> high{};
    high.with(ctx, [&low](auto const& held, std::uint64_t& outer) noexcept {
        low.with(held, [&outer](std::uint64_t& inner) noexcept { inner += outer; });
    });
    return 0;
}
