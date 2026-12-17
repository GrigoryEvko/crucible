// Negative compile test.  This file must fail to compile.
//
// The first half of a join runs on the joiner while a thief can run the
// second half, so the half passes the closure check of a body that runs
// beside others.  A half that writes a plain int of its caller through a
// reference races the other half, and the join refuses it.
//
// Expected diagnostic: the verdict of the closure check of join, which names
// the capture.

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
    int const count = cc::run_worker_pool<2>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                             cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
                                             [](Worker& caller) noexcept -> int {
                                                 int written = 0;
                                                 caller.join([&written](Worker& /*worker*/) noexcept { ++written; },
                                                             [](Worker& /*worker*/) noexcept {});
                                                 return written;
                                             })
                          .expect("a pool of two workers");
    return count;
}
