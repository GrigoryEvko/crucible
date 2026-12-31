// Negative-compile test.  This file must fail to compile.
//
// The body has the cell and the filler, and it fills through the cell.  The filler would still stand
// after that, and a second fill could follow (the rights of a request of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the door of the cell also takes the key of the filler, which the body has not.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& cell, auto source) noexcept {
        ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
        auto [completion, filler] = std::move(source).hold(::fixy::Unit{});
        cell.fill(filler, ctx, 1U);
        static_cast<void>(std::move(filler).fill(ctx, 2U));
        static_cast<void>(std::move(completion).wait(ctx));
    }));
    return 0;
}
