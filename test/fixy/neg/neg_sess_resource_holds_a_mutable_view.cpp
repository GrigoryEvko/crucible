// Negative compile test.  This file must fail to compile.
//
// The Resource holds a View in a mutable member.  Const does not reach such a
// member.  So a transport that gets the Resource as const could still put a View
// of its own array into it, and the caller would read it after the array ended.
// The mint refuses the Resource (KeepsNoLentBorrow of
// fixy/session/Admission.h).
//
// Expected diagnostic: the deleted mint of a Resource that can keep a borrow,
// with its reason.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_resource_holds_a_mutable_view_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    mutable ::fixy::View<int const> note{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_resource_holds_a_mutable_view_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_resource_holds_a_mutable_view_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    auto head = s::mint_session<Proto>(ctx, Wire{});
    auto at_end = std::move(head).send(1, [](Wire const& wire, int&) noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        Wire const& second = wire;
        second.note = local.view();
        return true;
    });
    Wire const back = std::move(at_end).close();
    return static_cast<int>(back.note.size());
}
