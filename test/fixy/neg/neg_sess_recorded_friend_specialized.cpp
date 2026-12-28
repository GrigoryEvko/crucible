// Negative compile test.  This file must fail to compile.
//
// A translation unit specializes the recorder and takes, from the
// specialization, the inner handle out of a live recorder.  The steps of
// that handle would then write nothing to the log.  The recorder
// befriends only the recording door, so no specialization of it reaches
// the inner handle of another.
//
// Expected diagnostic: the member is private in this context.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Recording.h>
#include <foundation/Quarantine.h>

namespace neg_sess_recorded_friend_specialized_types {
struct Tag {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    [[no_unique_address]] ::fixy::session::MoveOnlyResource one_holder{};
};
}  // namespace neg_sess_recorded_friend_specialized_types

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-recorded-takes](specialization): the fixture forges a Recorded that takes the inner handle of a live recorder")
namespace fixy::session {
template <>
class Recorded<neg_sess_recorded_friend_specialized_types::Tag> {
public:
    template <typename H>
    static auto steal(Recorded<H>&& recorder) {
        return std::move(recorder.inner_);
    }
};
}  // namespace fixy::session
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_recorded_friend_specialized_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    s::SessionEventLog log;
    auto recorded =
        s::mint_recorded_session(s::mint_session<s::Send<int, s::End>>(ctx, Wire{}),
                                 s::mint_session_event_writer(::foundation::effects::testing::test().alloc, log),
                                 s::RoleTagId{1}, s::RoleTagId{2});
    auto stolen = s::Recorded<Tag>::steal(std::move(recorded));
    std::move(stolen).detach(s::detach_reason::TestInstrumentation{});
    return 0;
}
