// The carrier reaches another host, so its two ends can be two builds of two
// versions, and a protocol with no Versioned at its root gets no session over
// it (CarrierFitsReach of fixy/session/Admission.h).

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

namespace s = fixy::session;

namespace neg_sess_unversioned_protocol_on_a_wire_types {
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
};
}  // namespace neg_sess_unversioned_protocol_on_a_wire_types

using namespace neg_sess_unversioned_protocol_on_a_wire_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<s::Send<int, s::End>>(ctx, Socket{});
    (void)handle;
    return 0;
}
