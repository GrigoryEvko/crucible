// A settled gate paid for its barrier, and its gate keeps the owner out.  So each path gives it
// to the last step, and no path drops it.

#include <foundation/core/RecallGate.h>
#include <foundation/os/ProcessBarrier.h>

#include <utility>

int main() {
    ::foundation::core::RecallGate<> gate{};
    auto const barrier = ::foundation::os::register_process_barrier().expect("the host has the barrier");
    auto settled = barrier.settle(gate.try_close().expect("no other recall runs"));
    if (gate.is_closed()) return 1;
    return std::move(settled).recall([]() noexcept {}) ? 0 : 1;
}
