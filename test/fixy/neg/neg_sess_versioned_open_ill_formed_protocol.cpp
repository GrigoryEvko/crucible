// The open door of a versioned session opens only a well-formed protocol.  A
// Versioned with a positional choice breaks rule 2 of the section on
// versions of fixy/session/Fold.h, so the gate of the door refuses it.

#include <fixy/Ctx.h>
#include <fixy/session/VersionedSession.h>

namespace s = fixy::session;

namespace neg_sess_versioned_open_ill_formed_protocol_types {
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
};
}  // namespace neg_sess_versioned_open_ill_formed_protocol_types

using namespace neg_sess_versioned_open_ill_formed_protocol_types;

using Proto =
    s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Select<s::Send<int, s::End>, s::Send<bool, s::End>>>;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    s::HelloBytes const accept{};
    auto opened = s::mint_versioned_session<Proto>(ctx, Socket{}, 1, accept.view());
    (void)opened;
    return 0;
}
