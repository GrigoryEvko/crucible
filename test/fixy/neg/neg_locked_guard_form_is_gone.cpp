// A guard of a Locked held the lock across the scope of the caller, beside
// the outer context.  The next lock in that scope took the outer context,
// which holds no level, so the order of design note 8 of fixy/os/SpinLock.h
// could not see it.  The guard form is a deleted member with its reason.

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
    ::fixy::spin::BlockingLocked<std::uint64_t, CountTag, ::fixy::GateLevel{1}> locked{};
    locked.lock(ctx);
    return 0;
}
