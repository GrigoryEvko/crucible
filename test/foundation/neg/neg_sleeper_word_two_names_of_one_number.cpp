// Negative compile test.  This file must fail to compile.
//
// The word holds the number of a state, so it cannot tell two enumerators with one
// number apart.  Here shut has the number of closed and the opposite answer.  A
// waiter would sleep in the state shut, which says that nobody waits there.  So
// no word takes the enum.
//
// Expected diagnostic: the class template refuses the enum, with a note on the
// concept that reads the answers.

#include <foundation/os/SleeperWord.h>

#include <cstdint>

namespace {

namespace os = ::foundation::os;

enum class DoorState : std::uint32_t {
    closed[[= os::waited_on{}]] = 0,
    shut[[= os::ends_waits{}]] = 0,
    open[[= os::ends_waits{}]] = 1,
};

}  // namespace

int main() { return sizeof(os::SleeperWord<DoorState>) == 4 ? 0 : 1; }
