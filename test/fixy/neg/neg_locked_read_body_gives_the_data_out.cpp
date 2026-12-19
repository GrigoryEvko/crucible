// A body of the read door of a const Locked gives back the reference to the
// data that the lock lent it.  The caller would read the data after the lock
// is given back, while the next holder writes it.  The result twin of the
// read door refuses the body with its reason.

#include <fixy/os/SpinLock.h>

#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace eff = ::foundation::effects;

namespace {

struct CountTag final {};
using BlockCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<std::uint64_t, CountTag, ::fixy::GateLevel{1}> locked{};
    std::uint64_t const& escaped = std::as_const(locked).with(
        ctx, [](std::uint64_t const& count) noexcept -> std::uint64_t const& { return count; });
    return static_cast<int>(escaped);
}
