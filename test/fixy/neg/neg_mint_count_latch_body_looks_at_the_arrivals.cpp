// Negative-compile test.  This file must fail to compile.
//
// The body takes the arrivals of a latch by a reference to const.  It can only look at them, so no
// slot arrives, and the mint waits for the last arrival for ever (the end of a right of
// fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason asks for the rights by value.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    auto body = [](auto& /*latch*/, auto const& arrivals) noexcept { static_cast<void>(sizeof(arrivals)); };
    static_cast<void>(cc::mint_count_latch<ParkAtOnce, 2>(ctx, sizes.view(), body));
    return 0;
}
