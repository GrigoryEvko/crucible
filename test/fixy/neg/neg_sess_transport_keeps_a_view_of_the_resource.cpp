// Negative compile test.  This file must fail to compile.
//
// A step lends the Resource to its transport for one call.  This write keeps
// a View of the words of the Resource in an Option that it captures by
// reference, so the View outlives the step.  The send refuses the write at
// its store twin, because the write stores a borrow outside the call
// (StoringBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted send of a value, with the reason of a body
// that stores a borrow.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_transport_keeps_a_view_of_the_resource_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedArray<int, 4> words{};
};
using Proto = s::Loop<s::Send<int, s::Continue>>;
}  // namespace neg_sess_transport_keeps_a_view_of_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using neg_sess_transport_keeps_a_view_of_the_resource_types::Proto;
    using neg_sess_transport_keeps_a_view_of_the_resource_types::Wire;
    const auto ctx = ::foundation::effects::testing::foreground();
    auto head = s::mint_session<Proto>(ctx, Wire{});
    ::fixy::Option<::fixy::View<int const, 4>> kept{};
    auto next = std::move(head).send(1, [&kept](Wire& wire, int&) noexcept {
        Wire const& lent = wire;
        kept = ::fixy::some(lent.words.view());
        return true;
    });
    std::move(next).detach(s::detach_reason::TestInstrumentation{});
    return kept.is_some() ? 1 : 0;
}
