// The recorder of a persisted log hashes each payload by its number, so a
// payload that declares no stable_number has no stored hash.  The mint stops
// the build, and the refusal names the payload and the family.

#include <fixy/Ctx.h>
#include <fixy/session/Recording.h>

namespace s = fixy::session;

namespace neg_sess_persisted_recorder_of_an_unnumbered_payload_types {
struct Unnumbered {
    int value = 0;
};
struct Wire {
    static constexpr s::SessionReach session_reach = s::SessionReach::Local;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
}  // namespace neg_sess_persisted_recorder_of_an_unnumbered_payload_types

using namespace neg_sess_persisted_recorder_of_an_unnumbered_payload_types;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    s::PersistedSessionEventLog log{s::SessionTagId{1}};
    auto recorded = s::mint_recorded_session(s::mint_session<s::Send<Unnumbered, s::End>>(ctx, Wire{}),
                                             s::mint_persisted_session_event_writer(ctx.cap().alloc, log),
                                             s::RoleTagId{1}, s::RoleTagId{2});
    static_cast<void>(recorded);
    return 0;
}
