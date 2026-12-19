// A body of the try of a Locked gives back the reference to the data that the
// lock lent it.  The caller would read and write the data after the lock is
// given back.  The try refuses the body with the reason of its twin, as the
// door with does.

#include <fixy/os/SpinLock.h>

#include <foundation/effects/Effect.h>

#include <cstdint>

namespace eff = ::foundation::effects;

namespace {

struct CountTag final {};
using BlockCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<std::uint64_t, CountTag, ::fixy::GateLevel{1}> locked{};
    locked.try_with(ctx, [](std::uint64_t& count) noexcept -> std::uint64_t& { return count; });
    return 0;
}
