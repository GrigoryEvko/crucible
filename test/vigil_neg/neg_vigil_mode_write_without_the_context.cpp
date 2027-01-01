// Negative-compile test.  This file must fail to compile.
//
// This unit defines Vigil::rollback, so the body below stands in a member of
// the Vigil.  It stops the replay with no foreground context.  The stop
// publishes the mode, so it takes the proof of the writer of the mode, which
// the producer claim makes only from that context.  A member that runs on
// another thread has no context, so it cannot write the mode.

#include <crucible/Vigil.h>

namespace crucible {

bool Vigil::rollback() {
    replay_.deactivate();
    return false;
}

}  // namespace crucible
