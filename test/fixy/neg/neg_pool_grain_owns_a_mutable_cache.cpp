// Negative compile test.  This file must fail to compile.
//
// The workers of a pool call the one object of a body of a grain at the same
// time, so each value that the body owns must be Shareable as well as
// Sendable.  A body that owns a cache with a mutable count is Sendable, but
// two threads would write its count at the same time, so for_each_grain
// refuses it.  The check of a body that one thread calls one time admits it.
//
// Expected diagnostic: the verdict of the closure check of for_each_grain,
// which names the capture and Shareable.

#include <fixy/Core.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using Worker = cc::PoolWorker<2, 0>;

namespace {
struct Cache {
    mutable int hits = 0;
};
}  // namespace

int main() {
    bool const has_ended =
        cc::run_worker_pool<2>(
            PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
            [](Worker& caller) noexcept -> bool {
                Cache const cache{};
                cc::TaskScope scope{};
                auto const grain = [cache](Worker& /*worker*/, ::foundation::core::GrainId /*grain*/) noexcept {
                    ++cache.hits;
                };
                return caller.for_each_grain(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{64}}, grain)
                    .is_ok();
            })
            .expect("a pool of two workers");
    return has_ended ? 0 : 1;
}
