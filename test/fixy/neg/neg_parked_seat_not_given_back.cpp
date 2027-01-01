// Negative compile test.  This file must fail to compile.
//
// A claim that ends with no give-back would leave its seat held for ever, and each later call
// would start a new thread in its place.
//
// Expected diagnostic: the rule must-consume, for the Option that can end with its claim.

#include <fixy/os/ParkedThreads.h>

namespace {

[[nodiscard]] bool is_seat_free(::fixy::thread::detail::ParkedSeat& seat) noexcept {
    auto const claim = seat.try_claim(0);
    return claim.is_some();
}

}  // namespace

int main() {
    ::fixy::thread::detail::ParkedSeat seat{};
    return is_seat_free(seat) ? 0 : 1;
}
