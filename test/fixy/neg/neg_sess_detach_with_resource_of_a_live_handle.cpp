// Negative compile test.  This file must fail to compile.
//
// detach_with_resource gives the Resource out only from a handle that the call
// consumes, so no live handle stands beside the Resource.  This code calls the
// door on a named handle and then sends through that handle.  The door takes no
// lvalue.
//
// Expected diagnostic: no detach_with_resource for an lvalue handle, because the
// object of the call is a reference.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_detach_with_resource_of_a_live_handle_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int last_sent = 0;
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_detach_with_resource_of_a_live_handle_types

int main() {
    using namespace neg_sess_detach_with_resource_of_a_live_handle_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    auto head = s::mint_session<Proto>(ctx, Wire{});
    Wire const back = head.detach_with_resource(s::detach_reason::TestInstrumentation{});
    auto at_end = std::move(head).send(1, [](Wire& wire, int& value) noexcept {
        wire.last_sent = value;
        return true;
    });
    return std::move(at_end).close().last_sent + back.last_sent;
}
