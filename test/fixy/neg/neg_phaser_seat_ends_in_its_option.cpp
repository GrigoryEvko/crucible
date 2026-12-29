// Negative-compile test.  This file must fail to compile.
//
// The body takes a seat out of the list and leaves it in its Option.  The seat would end there while
// the phaser still counts its party, and each other party would wait for ever (the end of a seat of
// fixy/concurrent/Phaser.h).
//
// Expected diagnostic: the Option is a linear sum that ends with its payload.

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/Phaser.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{1u};
    static_cast<void>(cc::mint_phaser<ParkAtOnce, 2>(sizes.view(), [](auto& /*phaser*/, auto seats) noexcept {
        auto forgotten = seats.take_last();
        std::move(seats).expect_empty("the phaser has one first party");
    }));
    return 0;
}
