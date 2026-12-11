// The mint refuses a versioned protocol with a positional choice, because the
// protocol is not well-formed.

#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_mint_versioned_positional_choice_types {
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
}  // namespace neg_sess_mint_versioned_positional_choice_types

using namespace neg_sess_mint_versioned_positional_choice_types;

using Proto =
    s::Versioned<s::Versions{.oldest = 1, .current = 2}, s::Select<s::Send<int, s::End>, s::Send<bool, s::End>>>;

int main() {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<Proto>(ctx, Wire{});
    (void)handle;
    return 0;
}
