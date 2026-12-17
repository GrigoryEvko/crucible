// Negative compile test.  This file must fail to compile.
//
// The worker of a run is a local of the run, so a body that gives back a Ref
// of its worker would give the caller a borrow that dangles after the run.
// The value of a body of a run is a FrameResult, which holds no borrow, so
// run refuses the body.
//
// Expected diagnostic: no candidate of run, with a note on FrameResult.

#include <fixy/Core.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;
using Worker = cc::PoolWorker<1, 1>;

int main() {
    ::fixy::Box<cc::PoolHost<1, 1>> const host =
        cc::mint_pool_host<1, 1>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                 cc::WorkerPlan<1>::flat(cc::WorkerCount{1}))
            .expect("a host of one seat");
    auto kept = host->run(RunCtx{eff::testing::bg()}, [](Worker& worker) noexcept { return ::fixy::to(worker); });
    static_cast<void>(kept);
    return 0;
}
