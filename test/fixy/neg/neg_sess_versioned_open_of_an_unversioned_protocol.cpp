// The open door of a versioned session agrees on a version of a Versioned
// protocol, so a protocol with no versions has no open door.

#include <fixy/Ctx.h>
#include <fixy/session/VersionedSession.h>

namespace s = fixy::session;

namespace neg_sess_versioned_open_of_an_unversioned_protocol_types {
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
};
}  // namespace neg_sess_versioned_open_of_an_unversioned_protocol_types

using namespace neg_sess_versioned_open_of_an_unversioned_protocol_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    s::HelloBytes const accept{};
    auto opened = s::mint_versioned_session<s::Send<int, s::End>>(ctx, Socket{}, 1, accept.view());
    (void)opened;
    return 0;
}
