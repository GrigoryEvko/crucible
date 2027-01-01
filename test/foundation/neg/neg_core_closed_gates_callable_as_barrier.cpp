// A barrier that ran before the last append says nothing about the gate of that append.  So the
// walk runs its barrier itself, and it takes no callable that leaves the barrier out.

#include <foundation/core/ClosedGates.h>
#include <foundation/os/ProcessBarrier.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::RecallGate<> first{};
    core::RecallGate<> second{};
    auto const barrier = ::foundation::os::register_process_barrier().expect("the host has the barrier");
    core::ClosedGates<int, 2> gates{};
    gates.append(1, first.try_close().expect("no other recall runs"));
    barrier.run();
    gates.append(2, second.try_close().expect("no other recall runs"));
    auto const has_run = []() noexcept {};
    std::move(gates).settle_each(has_run, [](int, core::SettledGate<core::RecallGate<>> settled) noexcept {
        static_cast<void>(std::move(settled).recall([]() noexcept {}));
    });
    return 0;
}
