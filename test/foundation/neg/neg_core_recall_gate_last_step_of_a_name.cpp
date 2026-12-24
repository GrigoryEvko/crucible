// The last step of a recall ends the right to the gate, so it takes the closed gate by
// move.  A call on a name would leave a closed gate that opens the gate one time more.

#include <foundation/core/RecallGate.h>

int main() {
    ::foundation::core::RecallGate<> gate{};
    auto closed = gate.try_close().expect("no other recall runs");
    return closed.recall([]() noexcept {}) ? 0 : 1;
}
