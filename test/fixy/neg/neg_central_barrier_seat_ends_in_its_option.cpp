// Negative-compile test.  This file must fail to compile.
//
// The body takes a seat of a central barrier out of the list and leaves it in its Option.  The seat
// would end there with no arrival, and each other slot would wait for ever (the end of a seat of
// fixy/concurrent/Barrier.h).
//
// Expected diagnostic: the Option is a linear sum that ends with its payload.

#include <fixy/Core.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/EventCount.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    static_cast<void>(cc::mint_central_barrier<ParkAtOnce, 2>(sizes.view(), [](auto& /*barrier*/, auto seats) noexcept {
        auto forgotten = seats.take_last();
        std::move(seats).expect_empty("the barrier has one slot");
    }));
    return 0;
}
