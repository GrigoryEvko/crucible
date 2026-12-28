// Negative compile test.  This file must fail to compile.
//
// A pin lends the pinned handle to its body, and the session goes on after the
// body.  A handle shows a Resource that has a borrow slot as const
// (ShownResource of fixy/session/Admission.h).  This body takes it for writing,
// to put a View of its own array into it, so the reference does not bind.  The
// context names one thread, because a pin takes no other context.
//
// Expected diagnostic: a reference to a Resource that is not const, bound to
// the const Resource, in the body.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_pin_body_writes_a_view_into_the_resource_types {
namespace s = ::fixy::session;
struct Here final {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Loop<s::Send<int, s::Continue>>;
}  // namespace neg_sess_pin_body_writes_a_view_into_the_resource_types

int main() {
    using namespace neg_sess_pin_body_writes_a_view_into_the_resource_types;
    const auto ctx = ::foundation::effects::testing::foreground<Here>();
    auto next = s::HandleFactory::pin(ctx, s::mint_session<Proto>(ctx, Wire{}), [](auto pinned) noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        Wire& second = pinned.resource();
        second.note = local.view();
        return pinned;
    });
    const int count = static_cast<int>(next.resource().note.size());
    std::move(next).detach(s::detach_reason::TestInstrumentation{});
    return count;
}
