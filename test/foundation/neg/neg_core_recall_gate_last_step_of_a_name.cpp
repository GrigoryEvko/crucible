// The last step of a recall ends the right to the gate, so it takes the settled gate by
// move.  A call on a name would leave a settled gate that opens the gate one time more.

#include <foundation/core/RecallGate.h>

int main() {
    ::foundation::core::RecallGate<::foundation::core::ProcessorLight> gate{};
    auto settled = ::foundation::core::ProcessorFence{}.settle(gate.try_close().expect("no other recall runs"));
    return settled.recall([]() noexcept {}) ? 0 : 1;
}
