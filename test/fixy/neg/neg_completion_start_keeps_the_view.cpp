// Negative-compile test.  This file must fail to compile.
//
// The body that starts the request stores a View of the buffer in a local of the caller.  The caller
// could read the buffer through it while the request writes (the request that does not start of
// fixy/concurrent/Completion.h).
//
// Expected diagnostic: the deleted twin of try_start for the body.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        ::fixy::HeapArray<std::uint32_t> buffer = ::foundation::core::mint_heap_array(
            ::foundation::effects::testing::test().alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<4>(),
            std::uint32_t{7});
        ::fixy::View<std::uint32_t const> kept{};
        auto submit = [&kept](auto& held, auto filler) noexcept -> ::fixy::Result<::fixy::Unit, decltype(filler)> {
            kept = held.view();
            return ::fixy::err(std::move(filler));
        };
        std::move(source).try_start(std::move(buffer), submit);
    }));
    return 0;
}
