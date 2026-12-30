// Negative compile test.  This file must fail to compile.
//
// for_each_grain drops the value of a body of a grain, so a body that gives a
// value fails GrainBody.  A grain that gives a value is a map of map_grains
// or reduce_grains, which keep the value of each grain.
//
// Expected diagnostic: no candidate of for_each_grain, with a note on
// GrainBody.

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
    bool const has_ended =
        cc::run_worker_pool<2>(
            PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
            [](Worker& caller) noexcept -> bool {
                cc::TaskScope scope{};
                auto const body = [](Worker& /*worker*/, ::foundation::core::GrainId grain) noexcept { return grain; };
                return caller.for_each_grain(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{64}}, body)
                    .is_ok();
            })
            .expect("a pool of two workers");
    return has_ended ? 0 : 1;
}
