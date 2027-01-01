// Negative-compile test.  This file must fail to compile.
//
// The code starts the request, keeps the filler, and takes the buffer back.  The request still writes
// the buffer then, and the code reads it (the request that does not start of
// fixy/concurrent/Completion.h).
//
// Expected diagnostic: a completion has no member that gives the buffer before the end.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

// The outside, which writes into the words of a request until the request ends.
struct Outside final {
    std::size_t words = 0;

    void start(::fixy::View<std::uint32_t const> buffer) noexcept { words += buffer.size(); }
};

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    Outside outside{};
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([&outside](auto& /*cell*/, auto source) noexcept {
        ::fixy::HeapArray<std::uint32_t> buffer = ::foundation::core::mint_heap_array(
            ::foundation::effects::testing::test().alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<4>(),
            std::uint32_t{7});
        outside.start(buffer.view());
        auto [completion, filler] = std::move(source).hold(std::move(buffer));
        auto const own_buffer = std::move(completion).take_back(std::move(filler));
        static_cast<void>(own_buffer.size());
    }));
    return outside.words == 4 ? 0 : 1;
}
