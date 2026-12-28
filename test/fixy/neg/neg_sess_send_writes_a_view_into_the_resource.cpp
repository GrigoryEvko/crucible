// Negative compile test.  This file must fail to compile.
//
// A step lends a Resource that has a borrow slot to its transport as const
// (LentResource of fixy/session/Admission.h).  This write takes the Resource
// for writing, to put a View of its own array into it.  The caller would read
// that View after the array ended, so the send refuses the shape of the write.
//
// Expected diagnostic: the deleted send of a value, with the reason of a write
// of another shape and the way out for a Resource with a borrow slot.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_send_writes_a_view_into_the_resource_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_send_writes_a_view_into_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using neg_sess_send_writes_a_view_into_the_resource_types::Proto;
    using neg_sess_send_writes_a_view_into_the_resource_types::Wire;
    const auto ctx = ::foundation::effects::testing::foreground();
    auto at_end = s::mint_session<Proto>(ctx, Wire{}).send(1, [](Wire& wire, int&) noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        Wire& second = wire;
        second.note = local.view();
        return true;
    });
    Wire const back = std::move(at_end).close();
    return static_cast<int>(back.note.size());
}
