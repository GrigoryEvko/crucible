// Negative-compile test.  This file must fail to compile.
//
// The outside is an object of the caller that remembers the View of the last request.  The object can
// read the buffer after the call, while the request writes it (the request that does not start of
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

// An outside with the View of its last request.
struct Outside final {
    ::fixy::View<std::uint32_t const> last{};

    void start(::fixy::View<std::uint32_t const> words) noexcept { last = words; }
};

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        Outside outside{};
        ::fixy::HeapArray<std::uint32_t> buffer = ::foundation::core::mint_heap_array(
            ::foundation::effects::testing::test().alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<4>(),
            std::uint32_t{7});
        auto submit = [&outside](auto& held, auto filler) noexcept -> ::fixy::Result<::fixy::Unit, decltype(filler)> {
            outside.start(held.view());
            return ::fixy::err(std::move(filler));
        };
        std::move(source).try_start(std::move(buffer), submit);
    }));
    return 0;
}
