// The local type of one role of a global type names its peers, and its dual
// is the local type of no role.  So the open door refuses it, and the role
// opens the view of its pair with the peer of the carrier.

#include <fixy/Ctx.h>
#include <fixy/session/Projection.h>
#include <fixy/session/VersionedSession.h>

namespace s = fixy::session;

namespace neg_sess_versioned_open_of_a_local_type_with_peers_types {
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
};
struct Coordinator {};
struct[[= ::foundation::reflect::stable_number{1}]] Hello {};
using SenderLocal =
    s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Send<s::PeerMsg<Coordinator, Hello, int>, s::End>>;
}  // namespace neg_sess_versioned_open_of_a_local_type_with_peers_types

using namespace neg_sess_versioned_open_of_a_local_type_with_peers_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    s::HelloBytes const accept{};
    auto opened = s::mint_versioned_session<SenderLocal>(ctx, Socket{}, 1, accept.view());
    (void)opened;
    return 0;
}
