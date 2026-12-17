// Negative compile test.  This file must fail to compile.
//
// The workers of a pool run the map of a reduce for its grains at the same
// time, so the map passes the closure check of a body that many threads
// call.  A map that writes a plain int of its caller through a reference
// races the other grains, and reduce_grains refuses it.
//
// Expected diagnostic: the verdict of the closure check of reduce_grains,
// which names the capture.

#include <fixy/Core.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using Worker = cc::PoolWorker<2, 0>;

int main() {
    std::uint64_t const sum =
        cc::run_worker_pool<2>(
            PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, cc::WorkerPlan<2>::flat(cc::WorkerCount{2}),
            [](Worker& caller) noexcept -> std::uint64_t {
                int written = 0;
                cc::TaskScope scope{};
                auto const map = [&written](::foundation::core::GrainId grain) noexcept -> std::uint64_t {
                    ++written;
                    return grain.raw();
                };
                return caller
                    .reduce_grains<64>(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{64}}, map,
                                       [](std::uint64_t left, std::uint64_t right) noexcept { return left + right; })
                    .expect("a loop with no cancel ends")
                    .expect("a plan of grains gives a sum");
            })
            .expect("a pool of two workers");
    return sum == 0 ? 0 : 1;
}
