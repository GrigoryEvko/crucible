// Negative compile test.  This file must fail to compile.
//
// The mint of a host takes heap storage for the host and for the frames of
// the threads of its seats.  A background context that owns no Alloc starts
// threads, but mint_pool_host refuses it and names the gate of a pool.
//
// Expected diagnostic: no candidate of mint_pool_host, with a note on
// CtxRunsWorkerPool.

#include <fixy/Core.h>
#include <fixy/concurrent/PoolHost.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

using NoAllocCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

int main() {
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    auto host = ::fixy::concurrent::mint_pool_host<1, 1>(NoAllocCtx{eff::testing::bg()},
                                                         ::fixy::thread::ThreadOptions{}, places.view());
    static_cast<void>(host);
    return 0;
}
