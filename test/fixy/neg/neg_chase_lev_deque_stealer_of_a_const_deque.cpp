// Negative compile test.  This file must fail to compile.
//
// A StealerEnd lends the deque to a thief that two threads can use, so the
// mint takes the deque by a reference that is not const.  A const deque gives
// no stealer end.
//
// Expected diagnostic: no candidate of mint_chase_lev_stealer for a const
// deque.

#include <fixy/concurrent/ChaseLevDeque.h>

#include <cstdint>

int main() {
    ::fixy::concurrent::ChaseLevDeque<std::uint64_t, 8> const deque{};
    auto const stealer = ::fixy::concurrent::mint_chase_lev_stealer(deque);
    static_cast<void>(stealer);
    return 0;
}
