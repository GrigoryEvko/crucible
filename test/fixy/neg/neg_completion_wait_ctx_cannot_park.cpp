// Negative-compile test.  This file must fail to compile.
//
// A wait for the end of a request can sleep.  The context owns no Block, so it fits no wait policy
// (CtxFitsWaitPolicy of fixy/concurrent/EventCount.h).  Such a caller asks with try_take.
//
// Expected diagnostic: no wait of the completion takes the context.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    namespace eff = ::foundation::effects;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        ::fixy::BgLoadCtx const wake_ctx{eff::testing::bg()};
        eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>> const ctx{eff::testing::bg()};
        auto [completion, filler] = std::move(source).hold(::fixy::Unit{});
        static_cast<void>(std::move(filler).fill(wake_ctx, 1U));
        static_cast<void>(std::move(completion).wait(ctx));
    }));
    return 0;
}
