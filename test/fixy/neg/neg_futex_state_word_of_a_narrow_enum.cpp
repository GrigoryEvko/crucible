// Negative compile test.  This file must fail to compile.
//
// The kernel reads a futex word of 32 bits, so the states of a state word are
// a scoped enum whose base is std::uint32_t.  An enum of one byte fails the
// concept FutexState.
//
// Expected diagnostic: the constraint FutexState of the state word.

#include <fixy/os/Futex.h>

#include <cstdint>

enum class NarrowState : std::uint8_t {
    first = 0,
    second = 1,
};

int main() {
    ::fixy::futex::StateWord<NarrowState> word{NarrowState::first};
    return word.load_acquire() == NarrowState::second ? 1 : 0;
}
