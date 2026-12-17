// Negative compile test.  This file must fail to compile.
//
// The two halves of a join run at the same time, and the door checks each
// half alone.  A half that owns a View of const ints is Sendable, but the
// other half could own a ViewMut of the same ints and write them while this
// half reads them.  So a value that a half owns is SendableBeside, and the
// join refuses the View.  The check of a body among others admits it.
//
// Expected diagnostic: the verdict of the closure check of join, which names
// the capture and the other half of the join.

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
    bool const has_ended =
        cc::run_worker_pool<2>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                               cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
                               [](Worker& caller) noexcept -> bool {
                                   ::fixy::FixedArray<int, 4> const data{};
                                   auto const view = data.view();
                                   caller.join([view](Worker& /*worker*/) noexcept { static_cast<void>(view.size()); },
                                               [](Worker& /*worker*/) noexcept {});
                                   return true;
                               })
            .expect("a pool of two workers");
    return has_ended ? 0 : 1;
}
