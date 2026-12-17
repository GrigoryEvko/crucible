// Negative compile test.  This file must fail to compile.
//
// A run on a host parks on the latches of its joins.  The foreground context
// owns no Block, so run refuses it and names the gate of a visitor.
//
// Expected diagnostic: no candidate of run, with a note on CtxVisitsPool.

#include <fixy/Core.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

int main() {
    ::fixy::Box<cc::PoolHost<1, 1>> const host =
        cc::mint_pool_host<1, 1>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                 cc::WorkerPlan<1>::flat(cc::WorkerCount{1}))
            .expect("a host of one seat");
    int const value =
        host->run(eff::testing::foreground(), [](cc::PoolWorker<1, 1>& /*worker*/) noexcept { return 1; });
    return value;
}
