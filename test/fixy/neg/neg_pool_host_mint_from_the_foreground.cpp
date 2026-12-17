// Negative compile test.  This file must fail to compile.
//
// The mint of a host starts the thread of each seat.  The foreground context
// starts no thread, so mint_pool_host refuses it and names the gate of a
// pool.
//
// Expected diagnostic: no candidate of mint_pool_host, with a note on
// CtxRunsWorkerPool.

#include <fixy/Core.h>
#include <fixy/concurrent/PoolHost.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    auto host = ::fixy::concurrent::mint_pool_host<1, 1>(::foundation::effects::testing::foreground(),
                                                         ::fixy::thread::ThreadOptions{}, places.view());
    static_cast<void>(host);
    return 0;
}
