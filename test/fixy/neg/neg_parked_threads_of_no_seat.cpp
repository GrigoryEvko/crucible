// Negative compile test.  This file must fail to compile.
//
// An owner of parked threads with no seat would send each call to new threads.  So the mint
// takes a count of at least one seat.
//
// Expected diagnostic: no candidate of mint_parked_threads, with a note on the count.

#include <fixy/os/ParkedThreads.h>
#include <foundation/effects/Ctx.h>

int main() {
    namespace eff = ::foundation::effects;
    using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    [[maybe_unused]] auto threads =
        ::fixy::thread::mint_parked_threads<0>(StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{});
    return 0;
}
