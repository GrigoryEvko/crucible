// Negative compile test.  This file must fail to compile.
//
// Each parked thread reads its seat at one address, so the owner of the seats does not move.
//
// Expected diagnostic: use of the deleted copy constructor of ParkedThreads, with its reason.

#include <fixy/os/ParkedThreads.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace eff = ::foundation::effects;
    using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    auto threads =
        ::fixy::thread::mint_parked_threads<2>(StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{});
    auto second = std::move(threads);
    return 0;
}
