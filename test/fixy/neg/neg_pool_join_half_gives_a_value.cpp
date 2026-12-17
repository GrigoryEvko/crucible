// Negative compile test.  This file must fail to compile.
//
// A join gives no value, so the value of a half would be lost.  A half that
// gives a value, such as a Result that the caller must read, fails JoinBody.
//
// Expected diagnostic: no candidate of join, with a note on JoinBody.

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
    bool const has_ended = cc::run_worker_pool<2>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                  cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
                                                  [](Worker& caller) noexcept -> bool {
                                                      caller.join([](Worker& /*worker*/) noexcept { return 1; },
                                                                  [](Worker& /*worker*/) noexcept {});
                                                      return true;
                                                  })
                               .expect("a pool of two workers");
    return has_ended ? 0 : 1;
}
