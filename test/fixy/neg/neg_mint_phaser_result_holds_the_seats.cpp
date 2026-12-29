// Negative-compile test.  This file must fail to compile.
//
// The body of mint_phaser gives the seats back as its result.  The phaser ends with the call, so
// each seat would name a phaser that no longer exists (the scope of fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the scope.

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/Phaser.h>

#include <cstdint>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    cc::mint_phaser<ParkAtOnce, 2>(sizes.view(), [](auto& /*phaser*/, auto seats) noexcept { return seats; });
    return 0;
}
