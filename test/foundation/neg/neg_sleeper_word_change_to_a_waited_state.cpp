// Negative compile test.  This file must fail to compile.
//
// change_to takes the mark of the sleepers off the word.  Here a changer moves a
// door from one state that threads wait on to a different one.  The sleepers of the
// first state would keep their sleep with no mark, and no later change would wake
// them.  So change_to takes only a state that ends the waits.
//
// Expected diagnostic: no candidate of change_to, with a note on the concept of a
// state that ends the waits.

#include <foundation/os/SleeperWord.h>

#include <cstdint>

namespace {

namespace os = ::foundation::os;

enum class DoorState : std::uint32_t {
    closed[[= os::waited_on{}]],
    half_open[[= os::waited_on{}]],
    open[[= os::ends_waits{}]],
};

}  // namespace

int main() {
    os::SleeperWord<DoorState> word{DoorState::closed};
    word.change_to<DoorState::half_open>();
    return 0;
}
