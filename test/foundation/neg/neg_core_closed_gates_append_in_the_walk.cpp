// One barrier serves the gates that closed before it.  A gate that closes in the walk closed behind
// the barrier, so its owner can still be inside.  The body of a walk reaches no list, so it cannot
// put such a gate beside the other ones.

#include <foundation/core/ClosedGates.h>
#include <foundation/os/ProcessBarrier.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::RecallGate<> first{};
    core::RecallGate<> late{};
    auto const barrier = ::foundation::os::register_process_barrier().expect("the host has the barrier");
    core::ClosedGates<int, 2> gates{};
    gates.append(1, first.try_close().expect("no other recall runs"));
    bool const has_run = std::move(gates).try_settle_each(
        barrier, [&gates, &late](int, core::SettledGate<core::RecallGate<>> settled) noexcept {
            static_cast<void>(std::move(settled).recall([]() noexcept {}));
            gates.append(2, late.try_close().expect("no other recall runs"));
        });
    return has_run ? 0 : 1;
}
