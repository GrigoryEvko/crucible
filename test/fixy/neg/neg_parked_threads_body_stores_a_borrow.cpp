// Negative compile test.  This file must fail to compile.
//
// The frame of a body ends before the call returns, also on a parked thread that goes on.  A
// body that can put a borrow of its own local into an object of the caller would leave a
// borrow of dead storage there.
//
// Expected diagnostic: no candidate of run_joined, with a note on the store gate.

#include <fixy/os/ParkedThreads.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

int main() {
    namespace eff = ::foundation::effects;
    using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    StarterCtx const ctx{eff::testing::bg()};
    auto threads = ::fixy::thread::mint_parked_threads<1>(ctx, ::fixy::thread::ThreadOptions{});
    ::foundation::core::View<int const> kept{};
    [[maybe_unused]] auto started =
        ::fixy::thread::run_joined(ctx, threads, [&kept]() noexcept { kept = ::foundation::core::View<int const>{}; });
    return 0;
}
