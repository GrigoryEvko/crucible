// Negative compile test.  This file must fail to compile.
//
// A seat of a phaser binds its phaser.  A phaser that is a temporary ends at
// the end of the full expression, so its seat would dangle before an
// arrival.  claim_seat of a temporary is deleted with its reason.
//
// Expected diagnostic: the use of the deleted claim_seat of a temporary, with
// its reason.

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/Phaser.h>

#include <cstdint>

int main() {
    ::fixy::FixedArray<std::uint32_t, 1> const sizes{2u};
    auto seat = ::fixy::concurrent::Phaser<::fixy::concurrent::Spin, 2>{sizes.view()}.claim_seat(
        ::fixy::concurrent::BarrierSlot{0});
    static_cast<void>(seat);
    return 0;
}
