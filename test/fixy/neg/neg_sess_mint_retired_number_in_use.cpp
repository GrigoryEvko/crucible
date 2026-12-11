// The mint refuses a protocol whose Retired retires a number that a label of
// the choice below declares, because the protocol is not well-formed.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_mint_retired_number_in_use_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct[[= ::foundation::reflect::stable_number{9}]] Shrink {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
}  // namespace neg_sess_mint_retired_number_in_use_types

using namespace neg_sess_mint_retired_number_in_use_types;

using Menu =
    s::Retired<9, s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Shrink, void>, s::End>>>;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<Menu>(ctx, Wire{});
    (void)handle;
    return 0;
}
