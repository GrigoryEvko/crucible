// A walk gives each gate of the list away.  A second walk of the list has no gate, so its barrier
// serves nothing, and the caller believes that it visited each owner two times.

#include <foundation/core/ClosedGates.h>
#include <foundation/os/ProcessBarrier.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::RecallGate<> gate{};
    auto const barrier = ::foundation::os::register_process_barrier().expect("the host has the barrier");
    auto const visit = [](int, core::SettledGate<core::RecallGate<>> settled) noexcept {
        static_cast<void>(std::move(settled).recall([]() noexcept {}));
    };
    core::ClosedGates<int, 2> gates{};
    gates.append(1, gate.try_close().expect("no other recall runs"));
    bool const has_run = std::move(gates).try_settle_each(barrier, visit);
    bool const has_run_again = std::move(gates).try_settle_each(barrier, visit);
    return has_run && has_run_again ? 0 : 1;
}
