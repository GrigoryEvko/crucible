// A machine bridge is pinned, and extract() && is the one door that takes
// its state.  This caller moves the machine that machine() lends and
// extracts it, so the bridge would keep a machine with no state.  The
// bridge lends the machine only as const, so the extract does not bind.

#include <fixy/session/MachineBridge.h>

#include <utility>

namespace extract_accessor_fixture {
struct Payload {
    int ticks = 0;
};
}  // namespace extract_accessor_fixture

int main() {
    using namespace extract_accessor_fixture;
    auto bridge = ::fixy::session::mint_session_from_machine<::fixy::session::End, Payload>();
    [[maybe_unused]] Payload taken = std::move(bridge.machine()).extract();
    return 0;
}
