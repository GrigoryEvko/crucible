// Negative-compile test.  This file must fail to compile.
//
// A SmallList keeps its first elements in its own bytes.  They move with the completion, and the
// request writes to their old place (the held object of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the deleted twin of hold for an object with elements in its own bytes.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/SmallList.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
        auto list = ::foundation::core::mint_small_list<std::uint32_t, 4>(::fixy::ElementCount{8});
        auto [completion, filler] = std::move(source).hold(std::move(list));
        static_cast<void>(std::move(filler).fill(ctx, 1U));
        static_cast<void>(std::move(completion).wait(ctx));
    }));
    return 0;
}
