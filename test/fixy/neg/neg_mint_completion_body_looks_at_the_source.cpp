// Negative-compile test.  This file must fail to compile.
//
// The body takes the source by a reference to const, so it can start no request and cannot end the
// source.  The scope gives the source by value (the end of a right of fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted twin of the mint, with the reason of the scope.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>

#include <cstdint>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto const& /*source*/) noexcept {});
    return 0;
}
