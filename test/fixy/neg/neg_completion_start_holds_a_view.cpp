// Negative-compile test.  This file must fail to compile.
//
// The caller starts a request with a View.  It keeps the owner, so it could write or end the buffer
// while the request runs (the held object of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the deleted twin of try_start for the held object.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::FixedArray<std::uint32_t, 4> const words{};
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([&words](auto& /*cell*/, auto source) noexcept {
        std::move(source).try_start(
            words.view(), [](auto& /*held*/, auto filler) noexcept -> ::fixy::Result<::fixy::Unit, decltype(filler)> {
                return ::fixy::err(std::move(filler));
            });
    }));
    return 0;
}
