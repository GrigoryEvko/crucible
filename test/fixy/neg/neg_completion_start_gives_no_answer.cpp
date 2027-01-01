// Negative-compile test.  This file must fail to compile.
//
// The body starts the request and gives no answer, so the door cannot tell if the outside took the
// request (the request that does not start of fixy/concurrent/Completion.h).  A request that the
// outside never refuses starts with hold.
//
// Expected diagnostic: the deleted twin of try_start for the body.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    cc::FillerPlace<std::uint32_t> place{};
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([&place](auto& /*cell*/, auto source) noexcept {
        std::move(source).try_start(::fixy::Unit{},
                                    [&place](auto& /*held*/, auto filler) noexcept { place.put(std::move(filler)); });
    }));
    return 0;
}
