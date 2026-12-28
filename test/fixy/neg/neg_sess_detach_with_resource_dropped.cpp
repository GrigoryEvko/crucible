// Negative compile test.  This file must fail to compile.
//
// detach_with_resource gives the Resource back, and a caller that drops the
// result loses the Resource.  The door is nodiscard with that reason, and each
// warning is an error.  A caller that wants no Resource calls detach.
//
// Expected diagnostic: the ignored result of the door, with its reason.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_detach_with_resource_dropped_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int last_sent = 0;
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_detach_with_resource_dropped_types

int main() {
    using namespace neg_sess_detach_with_resource_dropped_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    s::mint_session<Proto>(ctx, Wire{}).detach_with_resource(s::detach_reason::TestInstrumentation{});
    return 0;
}
