// Negative compile test.  This file must fail to compile.
//
// The steals of a pool pick the member that runs a half, so the index of the
// worker that a half takes is a value of the schedule.  Its read takes the
// bare tag of Nondet, and a read with no tag does not compile.
//
// Expected diagnostic: no candidate of index, with a note on the parameter
// of the tag.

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
    bool const is_first = cc::run_worker_pool<2>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                 cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
                                                 [](Worker& caller) noexcept -> bool { return caller.index() == 0; })
                              .expect("a pool of two workers");
    return is_first ? 0 : 1;
}
