// Negative compile test.  This file must fail to compile.
//
// The workers of a pool run the grains of a loop at the same time, so a body
// of a grain passes the closure check of a body that many threads call.  A
// body that writes a plain int of its caller through a reference races the
// other grains, and for_each_grain refuses it.
//
// Expected diagnostic: the verdict of the closure check of for_each_grain,
// which names the capture.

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

int main() {
    int const count =
        cc::run_worker_pool<2>(
            PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
            [](Worker& caller) noexcept -> int {
                int written = 0;
                cc::TaskScope scope{};
                auto const grain = [&written](Worker& /*worker*/, ::foundation::core::GrainId /*grain*/) noexcept {
                    ++written;
                };
                static_cast<void>(
                    caller.for_each_grain(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{64}}, grain));
                return written;
            })
            .expect("a pool of two workers");
    return count;
}
