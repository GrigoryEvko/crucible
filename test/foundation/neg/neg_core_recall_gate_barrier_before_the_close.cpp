// A barrier from before the close says nothing about the mark of the gate: the owner can enter
// between the two.  That barrier took no gate, so the closed gate has no last step.

#include <foundation/core/RecallGate.h>
#include <foundation/os/ProcessBarrier.h>

#include <utility>

int main() {
    ::foundation::core::RecallGate<> gate{};
    auto const barrier = ::foundation::os::register_process_barrier().expect("the host has the barrier");
    barrier.run();
    auto closed = gate.try_close().expect("no other recall runs");
    return std::move(closed).recall([]() noexcept {}) ? 0 : 1;
}
