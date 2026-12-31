// Negative-compile test.  This file must fail to compile.
//
// The body gives the source of its cell back.  The cell ends with the call, so a request that
// starts later would fill a cell that is gone (the scope of a cell of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the deleted twin of the mint, with the reason of the scope.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>

#include <cstdint>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept { return source; });
    return 0;
}
