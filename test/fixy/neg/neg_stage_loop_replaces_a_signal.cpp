// A loop over a flag whose sender sets the flag two times in one period.  The store waits for nothing, so
// the second signal can replace the first one before the receiver took it.  The receiver then waits for a
// signal that never comes.  The door looks for the order from each receive to the next send, and it
// finds none.
//
// The loop whose sender waits for an answer is the correct twin, which test_loop_room.cpp admits and
// runs.

#include "../period_loop.h"

namespace neg_stage_loop_replaces_a_signal_types {

constexpr int require_live() noexcept {
    ::fixy::concurrent::ensure_loop_live<::period_loop::Loop<::period_loop::Flag, 1, 1>>();
    return 0;
}

}  // namespace neg_stage_loop_replaces_a_signal_types

using namespace neg_stage_loop_replaces_a_signal_types;

int main() { return require_live(); }
