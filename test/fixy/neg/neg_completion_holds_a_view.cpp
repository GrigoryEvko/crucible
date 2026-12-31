// Negative-compile test.  This file must fail to compile.
//
// A View copies, so the caller would keep one and read the buffer while the request writes it.
// A request holds the owner of its buffer (the held object of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the deleted twin of hold for an object that copies.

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
    ::fixy::FixedArray<std::uint32_t, 4> const words{};
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([&words](auto& /*cell*/, auto source) noexcept {
        ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
        auto [completion, filler] = std::move(source).hold(::fixy::View<std::uint32_t const>{words.view()});
        static_cast<void>(std::move(filler).fill(ctx, 1U));
        static_cast<void>(std::move(completion).wait(ctx));
    }));
    return 0;
}
