// Negative compile test.  This file must fail to compile.
//
// A call with more bodies than the owner has seats would start new threads each time.  The
// types state both counts, so the door refuses the call.
//
// Expected diagnostic: the static assertion of run_joined with its reason.

#include <fixy/os/ParkedThreads.h>
#include <foundation/effects/Ctx.h>

int main() {
    namespace eff = ::foundation::effects;
    using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    StarterCtx const ctx{eff::testing::bg()};
    auto threads = ::fixy::thread::mint_parked_threads<2>(ctx, ::fixy::thread::ThreadOptions{});
    [[maybe_unused]] auto started =
        ::fixy::thread::run_joined(ctx, threads, []() noexcept {}, []() noexcept {}, []() noexcept {});
    return 0;
}
