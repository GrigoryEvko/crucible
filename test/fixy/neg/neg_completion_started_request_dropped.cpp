// Negative-compile test.  This file must fail to compile.
//
// The code asks only for the source and the buffer of a refused request.  When the outside took the
// request, the completion would end there with the buffer, while the request writes it (the request
// that does not start of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the Result gives no Option of its error, because its value owes a consume.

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
        auto submit = [&place](auto& /*held*/, auto filler) noexcept -> ::fixy::Result<::fixy::Unit, decltype(filler)> {
            place.put(std::move(filler));
            return ::fixy::Unit{};
        };
        static_cast<void>(std::move(source).try_start(::fixy::Unit{}, submit).err());
    }));
    return 0;
}
