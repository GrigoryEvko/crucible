// Negative compile test.  This file must fail to compile.
//
// The worker of the caller of run_worker_pool is a local of the call, so a
// body that gives back a Ref of its worker would give the caller a borrow
// that dangles after the call.  The value of the body is a
// FrameResult, which holds no borrow, so run_worker_pool refuses the body.
//
// Expected diagnostic: no candidate of run_worker_pool, with a note on
// FrameResult.

#include <fixy/Core.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using Worker = cc::PoolWorker<2, 0>;

int main() {
    auto kept = cc::run_worker_pool<2>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                       cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
                                       [](Worker& worker) noexcept { return ::fixy::to(worker); });
    static_cast<void>(kept);
    return 0;
}
