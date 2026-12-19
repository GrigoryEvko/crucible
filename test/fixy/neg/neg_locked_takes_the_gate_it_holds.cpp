// A body takes the lock that it holds.  The thread would wait on itself.  The
// held context of the body holds the level of the lock, and the same level is
// not above it, so the door gives the order refusal (design note 8 of
// fixy/os/SpinLock.h).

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
    locked.with(ctx, [&locked](auto const& held, std::uint64_t&) noexcept {
        locked.with(held, [](std::uint64_t& count) noexcept { ++count; });
    });
    return 0;
}
