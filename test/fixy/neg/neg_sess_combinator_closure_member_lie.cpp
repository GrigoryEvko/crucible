// Negative compile test.  This file must fail to compile.
//
// The members_of of GCC 16 lists no alias member whose target is a closure
// type, so the member check reads such a member on a copy of the node with
// a stand-in.  An explicit specialization of Send for a closure payload
// gives its message_type member a different closure.  The specialization
// has its own source location, so the copy does not speak for it, and the
// mint refuses the node whose member disagrees with its argument.
//
// Expected diagnostic: Protocol_Specialized_Combinator.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/Quarantine.h>

namespace neg_sess_combinator_closure_member_lie_types {
using Sent = decltype([] {});
using Claimed = decltype([](int) {});
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
}  // namespace neg_sess_combinator_closure_member_lie_types

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-send-message](specialization): the fixture forges a Send whose message_type is a different closure")
template <>
struct fixy::session::Send<neg_sess_combinator_closure_member_lie_types::Sent, ::fixy::session::End> {
    using message_type = neg_sess_combinator_closure_member_lie_types::Claimed;
    using next = ::fixy::session::End;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_combinator_closure_member_lie_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<s::Send<Sent, s::End>>(ctx, Wire{});
    std::move(handle).detach(s::detach_reason::TestInstrumentation{});
    return 0;
}
