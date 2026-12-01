// A token for a federation peer comes only from a handshake that
// verifies.  The claim of a singleton root refuses a federation peer tag, as
// the plain root mint does, so no call site claims a peer token from
// nothing.  The note names the concept that refuses the tag.

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct PeerOrg {};
using Peer = ::foundation::permissions::tag::FederatedPeer<PeerOrg>;
}  // namespace

int main() {
    ::foundation::permissions::with_singleton_root<Peer>(
        [](::foundation::permissions::ErasedPermission<Peer>&& token) noexcept { return std::move(token); });
    return 0;
}
