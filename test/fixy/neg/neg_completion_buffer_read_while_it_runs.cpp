// Negative-compile test.  This file must fail to compile.
//
// A request writes its buffer while it runs.  The code took a View of the buffer, gave the buffer to
// the request, and reads the View before the end of the request.  That read races with the request
// (the held object of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the use of the View after the call that took its buffer.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    return static_cast<int>(
        cc::mint_completion<ParkAtOnce, std::uint32_t>([&ctx](auto& /*cell*/, auto source) noexcept {
            ::fixy::HeapArray<std::uint32_t> buffer = ::foundation::core::mint_heap_array(
                ::foundation::effects::testing::test().alloc,
                ::foundation::core::HeapCount<std::uint32_t>::constant<4>(), std::uint32_t{7});
            ::fixy::View<std::uint32_t const> const words = buffer.view();
            auto [completion, filler] = std::move(source).hold(std::move(buffer));
            std::uint32_t early = 0;
            for (std::uint32_t const word : words)
                early += word;
            static_cast<void>(std::move(filler).fill(ctx, 1U));
            auto [value, own_buffer] = std::move(completion).wait(ctx);
            static_cast<void>(own_buffer);
            return value + early;
        }));
}
