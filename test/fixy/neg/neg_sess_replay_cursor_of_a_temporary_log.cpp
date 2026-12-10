// Negative compile test.  This file must fail to compile.
//
// The cursor of a replay reads the events of its log in place.  A temporary
// log ends at the end of the statement, so the cursor refuses it.
//
// Expected diagnostic: [Replay_Log_Temporary].
#include <fixy/session/Replay.h>

namespace s = fixy::session;

int main() {
    s::ReplayCursor cursor{s::SessionEventLog{}};
    static_cast<void>(cursor.size());
    return 0;
}
