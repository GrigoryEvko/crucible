// Negative compile test.  This file must fail to compile.
//
// The body under a lock of foundation/Locked.h starts a run on a host of a pool, with a
// context that the lock did not see.  The caller of the run can sleep in the section, or
// help with a job that takes the same lock.  So a host states parks_its_caller{}, and
// LockBody refuses the body.

#include <fixy/concurrent/PoolHost.h>
#include <foundation/Locked.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
using Host = ::fixy::concurrent::PoolHost<2, 1>;
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

namespace {
[[maybe_unused]] void run_under_the_lock(Host const& host, ::foundation::Locked<int>& count) noexcept {
    static_cast<void>(count.try_with([&host](int& value) noexcept {
        value += host.run(RunCtx{eff::testing::bg()}, [](Host::Worker&) noexcept { return 1; });
    }));
}
}  // namespace

int main() { return 0; }
