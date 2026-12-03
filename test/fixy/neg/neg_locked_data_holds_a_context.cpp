// A Locked of data that holds a context.  A body that gets the data would
// take the next gate with that context, which holds no level, so the order of
// design note 8 of fixy/os/SpinLock.h would not see it.  Locked refuses such
// data.

#include <fixy/os/SpinLock.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace eff = ::foundation::effects;

namespace {
struct StateTag final {};
using BlockCtx = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;
struct StateWithContext {
    BlockCtx ctx;
    std::uint64_t count = 0;
};
}  // namespace

int main() {
    return static_cast<int>(sizeof(::fixy::spin::BlockingLocked<StateWithContext, StateTag, ::fixy::GateLevel{1}>));
}
