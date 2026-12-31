// Negative compile test.  This file must fail to compile.
//
// Each state of a SleeperWord says if a thread waits on it.  Here a door gets the
// new state jammed with no answer.  A thread could sleep in that state while no
// changer knows that it must wake it, so no word takes the enum.
//
// Expected diagnostic: the class template refuses the enum, with a note on the
// concept that reads the answers.

#include <foundation/os/SleeperWord.h>

#include <cstdint>

namespace {

namespace os = ::foundation::os;

enum class DoorState : std::uint32_t {
    closed[[= os::waited_on{}]],
    open[[= os::ends_waits{}]],
    jammed,
};

}  // namespace

int main() { return sizeof(os::SleeperWord<DoorState>) == 4 ? 0 : 1; }
