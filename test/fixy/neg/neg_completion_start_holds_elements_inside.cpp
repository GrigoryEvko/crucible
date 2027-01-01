// Negative-compile test.  This file must fail to compile.
//
// A SmallList keeps its first elements in its own bytes.  They move when try_start gives the
// completion, and the request writes to their old place (the held object of
// fixy/concurrent/Completion.h).
//
// Expected diagnostic: the deleted twin of try_start for the held object.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/SmallList.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        auto list = ::foundation::core::mint_small_list<std::uint32_t, 4>(::fixy::ElementCount{8});
        std::move(source).try_start(
            std::move(list),
            [](auto& /*held*/, auto filler) noexcept -> ::fixy::Result<::fixy::Unit, decltype(filler)> {
                return ::fixy::err(std::move(filler));
            });
    }));
    return 0;
}
