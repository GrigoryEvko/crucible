// One barrier serves one recall of a gate.  After the last step the gate is open, and the owner
// can be inside again, so a second recall of the same settled gate has no barrier.

#include <foundation/core/RecallGate.h>
#include <foundation/os/ProcessBarrier.h>

#include <utility>

int main() {
    ::foundation::core::RecallGate<> gate{};
    auto const barrier = ::foundation::os::register_process_barrier().expect("the host has the barrier");
    auto settled = barrier.settle(gate.try_close().expect("no other recall runs"));
    bool const has_run = std::move(settled).recall([]() noexcept {});
    bool const has_run_again = std::move(settled).recall([]() noexcept {});
    return has_run && has_run_again ? 0 : 1;
}
