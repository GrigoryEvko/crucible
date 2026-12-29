// Negative-compile test.  This file must fail to compile.
//
// The body of mint_central_barrier gives the seats back as its result.  The barrier ends with the
// call, so each seat would name a barrier that no longer exists (the scope of
// fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the scope.

#include <fixy/Core.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/EventCount.h>

#include <cstdint>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    cc::mint_central_barrier<ParkAtOnce, 2>(sizes.view(), [](auto& /*barrier*/, auto seats) noexcept { return seats; });
    return 0;
}
