// Negative compile test.  This file must fail to compile.
//
// The body of with_session holds the handle, and the Resource goes back to the
// caller after the body.  A handle shows a Resource that has a borrow slot as
// const (ShownResource of fixy/session/Admission.h).  This body takes it for
// writing, to put a View of its own array into it, so the reference does not
// bind.
//
// Expected diagnostic: a reference to a Resource that is not const, bound to
// the const Resource, in the body.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_with_session_body_writes_a_view_into_the_resource_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_with_session_body_writes_a_view_into_the_resource_types

int main() {
    using namespace neg_sess_with_session_body_writes_a_view_into_the_resource_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    Wire const back = s::with_session<Proto>(ctx, Wire{}, [](auto head) noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        Wire& second = head.resource();
        second.note = local.view();
        return std::move(head).send(1, [](Wire const&, int&) noexcept { return true; });
    });
    return static_cast<int>(back.note.size());
}
