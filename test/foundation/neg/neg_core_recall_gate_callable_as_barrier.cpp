// A callable can do nothing at all, so it is no barrier of a recall.  A test that needs no barrier
// says so with the Test context (foundation/RecallGateTesting.h).

#include <foundation/core/RecallGate.h>

int main() {
    ::foundation::core::RecallGate<> gate{};
    return gate.recall([]() noexcept {}, []() noexcept {}) ? 0 : 1;
}
