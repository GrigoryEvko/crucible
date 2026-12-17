// Negative compile test.  This file must fail to compile.
//
// A join of a pool takes each half by move, so that two halves are two
// objects.  One mutable half named two times would run on two threads at the
// same time, and both would write its count.
//
// Expected diagnostic: the deleted join, with its reason.

#include <fixy/Core.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using Worker = cc::PoolWorker<2, 0>;

int main() {
    bool const has_run =
        cc::run_worker_pool<2>(
            PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
            [](Worker& caller) noexcept {
                auto half = [count = std::uint32_t{0}](Worker& /*worker*/) mutable noexcept { ++count; };
                caller.join(half, half);
                return true;
            })
            .expect("a pool of two workers");
    return has_run ? 0 : 1;
}
