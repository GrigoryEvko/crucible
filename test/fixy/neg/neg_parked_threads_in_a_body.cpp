// Negative compile test.  This file must fail to compile.
//
// One thread uses an owner of parked threads.  A body that captures the owner would make a
// call on it from a second thread, while the caller holds its seats.
//
// Expected diagnostic: the verdict of the closure check of run_joined, which names the capture.

#include <fixy/os/ParkedThreads.h>
#include <foundation/effects/Ctx.h>

int main() {
    namespace eff = ::foundation::effects;
    using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    StarterCtx const ctx{eff::testing::bg()};
    auto threads = ::fixy::thread::mint_parked_threads<2>(ctx, ::fixy::thread::ThreadOptions{});
    [[maybe_unused]] auto started = ::fixy::thread::run_joined(
        ctx, threads,
        [&threads](auto const& own_ctx) noexcept {
            static_cast<void>(::fixy::thread::run_joined(own_ctx, threads, []() noexcept {}));
        },
        []() noexcept {});
    return 0;
}
