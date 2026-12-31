// Negative compile test.  This file must fail to compile.
//
// Each answer of an enum stands at an enumerator.  Here a changer moves a door to a
// cast number that no enumerator names.  No answer says if a thread waits there, so
// change_to takes only a state that the enum names.
//
// Expected diagnostic: no candidate of change_to, with a note on the concept of a
// constant that is a state of its type.

#include <foundation/os/SleeperWord.h>

#include <cstdint>

namespace {

namespace os = ::foundation::os;

enum class DoorState : std::uint32_t {
    closed[[= os::waited_on{}]] = 0,
    open[[= os::ends_waits{}]] = 1,
};

}  // namespace

int main() {
    os::SleeperWord<DoorState> word{DoorState::closed};
    word.change_to<static_cast<DoorState>(7)>();
    return 0;
}
