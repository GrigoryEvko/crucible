// Negative compile test.  This file must fail to compile.
//
// A claim is the one right to the thread of a seat.  A copy would give the seat back a second
// time, while a later call holds it, and two calls would then give one thread two bodies.
//
// Expected diagnostic: use of the deleted copy constructor of the claim, with its reason.

#include <fixy/os/ParkedThreads.h>

#include <utility>

int main() {
    ::fixy::thread::detail::ParkedSeat seat{};
    seat.try_claim(0).match(
        [](auto claim) noexcept {
            auto second = claim;
            std::move(claim).give_back();
            std::move(second).give_back();
        },
        []() noexcept {});
    return 0;
}
