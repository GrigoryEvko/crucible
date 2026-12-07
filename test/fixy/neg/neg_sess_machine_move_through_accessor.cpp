// A machine bridge is pinned, and extract() && is the one door that takes
// its state.  This caller moves the machine that machine() lends into a
// door that consumes a machine, the shape of transition_to, so the bridge
// would keep a machine with no state.  The bridge lends the machine only
// as const, so the move does not bind to the consuming door.

#include <fixy/Machine.h>
#include <fixy/session/MachineBridge.h>

#include <utility>

namespace move_accessor_fixture {
struct Payload {
    int ticks = 0;
};
constexpr auto consume_machine = [](::fixy::Machine<Payload>&& machine) noexcept {
    return std::move(machine).extract();
};
}  // namespace move_accessor_fixture

int main() {
    using namespace move_accessor_fixture;
    auto bridge = ::fixy::session::mint_session_from_machine<::fixy::session::End, Payload>();
    [[maybe_unused]] Payload taken = consume_machine(std::move(bridge.machine()));
    return 0;
}
