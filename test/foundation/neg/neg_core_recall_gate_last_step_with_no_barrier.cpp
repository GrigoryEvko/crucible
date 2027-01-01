// A closed gate went through no barrier, so the owner can still be inside with the state.  The
// last step stands at the gate that comes back from a barrier.

#include <foundation/core/RecallGate.h>

#include <utility>

int main() {
    ::foundation::core::RecallGate<> gate{};
    auto closed = gate.try_close().expect("no other recall runs");
    return std::move(closed).recall([]() noexcept {}) ? 0 : 1;
}
