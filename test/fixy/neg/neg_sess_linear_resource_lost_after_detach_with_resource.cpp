// Negative compile test.  This file must fail to compile.
//
// A linear Resource stays linear in the result of detach_with_resource.  This
// code puts the result into an Option and lets the Option end full, so nobody
// consumes the Resource.  The rule must-consume of the plugin refuses such an
// end of a linear sum in each build.
//
// Expected diagnostic: a linear sum that can end full, and the Option of the
// Resource.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_linear_resource_lost_after_detach_with_resource_types {
namespace s = ::fixy::session;
class [[nodiscard]][[= ::foundation::linear::linear{}]] Ticket final {
public:
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    constexpr Ticket() noexcept = default;
    constexpr Ticket(Ticket&&) noexcept = default;
    constexpr Ticket& operator=(Ticket&&) noexcept { return *this; }
    Ticket(Ticket const&) = delete("a ticket has one holder");
    Ticket& operator=(Ticket const&) = delete("a ticket has one holder");
    constexpr ~Ticket() = default;
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_linear_resource_lost_after_detach_with_resource_types

namespace {

using namespace neg_sess_linear_resource_lost_after_detach_with_resource_types;

[[nodiscard]] int lose_a_ticket() noexcept {
    const auto ctx = ::foundation::effects::testing::foreground();
    ::fixy::Option<Ticket> const held = ::fixy::Option<Ticket>::some(
        s::mint_session<Proto>(ctx, Ticket{}).detach_with_resource(s::detach_reason::TestInstrumentation{}));
    return held.is_some() ? 1 : 0;
}

}  // namespace

int main() { return lose_a_ticket(); }
