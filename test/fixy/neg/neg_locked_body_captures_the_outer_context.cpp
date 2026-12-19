// A body captures the context of the caller and takes the next lock with it.
// That context holds no level, so the door of the next lock would read no
// order, and the inverted pair of locks would compile.  The body reaches a
// context that can take a gate, so the door gives the refusal of the context
// twin (design note 8 of fixy/os/SpinLock.h).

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
    high.with(ctx, [&low, &ctx](std::uint64_t& outer) noexcept {
        low.with(ctx, [&outer](std::uint64_t& inner) noexcept { inner += outer; });
    });
    return 0;
}
