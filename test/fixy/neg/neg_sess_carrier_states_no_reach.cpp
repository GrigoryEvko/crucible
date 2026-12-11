// The carrier of the session states no reach, so it could leave its process
// with a protocol that has no versions, and the mint refuses it
// (CarrierFitsReach of fixy/session/Admission.h).

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

namespace s = fixy::session;

namespace neg_sess_carrier_states_no_reach_types {
struct Wire {};
}  // namespace neg_sess_carrier_states_no_reach_types

using namespace neg_sess_carrier_states_no_reach_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<s::Send<int, s::End>>(ctx, Wire{});
    (void)handle;
    return 0;
}
