// The owner reads from the result of own whether its body ran.  A body that gives a value
// would lose it, so the gate takes only a body that gives nothing.

#include <foundation/core/RecallGate.h>

int main() {
    ::foundation::core::RecallGate<> gate{};
    return gate.own([]() noexcept { return 7; }) ? 0 : 1;
}
