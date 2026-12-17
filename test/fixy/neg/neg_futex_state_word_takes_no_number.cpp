// Negative compile test.  This file must fail to compile.
//
// A state word holds only the states of its enum, so no number that names no
// state reaches the futex word.  A store of a raw number has no conversion to
// the state.
//
// Expected diagnostic: no conversion from the number to the state.

#include <fixy/os/Futex.h>

#include <cstdint>

enum class DoorState : std::uint32_t {
    shut = 0,
    open = 1,
};

int main() {
    ::fixy::futex::StateWord<DoorState> word{DoorState::shut};
    word.store_release(std::uint32_t{2});
    return word.load_acquire() == DoorState::open ? 1 : 0;
}
