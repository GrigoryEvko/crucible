// Negative compile test.  This file must fail to compile.
//
// A branch calls its stop test before each try of the read of the word, and a
// call is no consume.  A stop test that holds a linear value by move would end
// it with no consume, so the branch refuses the stop test.
//
// Expected diagnostic: the deleted twin of the branch with a stop test, and the
// text of CRUCIBLE_LINEAR_BODY_REFUSAL of foundation/core/DoorGates.h.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/LabelWord.h>

#include <foundation/core/Choice.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace neg_sess_branch_stop_holds_linear_types {
struct Box {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int value = 0;
};
struct FindNoWord {
    ::foundation::core::Option<::fixy::session::LabelWord> operator()(Box&) const noexcept {
        return ::foundation::core::none;
    }
};
struct Kept final {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace neg_sess_branch_stop_holds_linear_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_branch_stop_holds_linear_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<s::Offer<s::Recv<int, s::End>, s::End>>(ctx, Box{});
    auto const enter = [](auto branch) noexcept { std::move(branch).detach(s::detach_reason::TestInstrumentation{}); };
    auto kept = ::foundation::permissions::mint_permission_root<Kept>();
    auto result = s::HandleFactory::branch(std::move(head), FindNoWord{}, enter,
                                           [held = std::move(kept)]() noexcept { return true; });
    static_cast<void>(result);
    return 0;
}
