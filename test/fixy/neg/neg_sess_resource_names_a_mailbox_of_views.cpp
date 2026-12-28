// Negative compile test.  This file must fail to compile.
//
// The Resource names a mailbox through a Ref, and the mailbox holds a View.
// Const does not reach the target of a Ref.  So a transport that gets the
// Resource as const could still put a View of its own array into the mailbox,
// and the caller would read it after the array ended.  The mint refuses the
// Resource (KeepsNoLentBorrow of fixy/session/Admission.h).
//
// Expected diagnostic: the deleted mint of a Resource that can keep a borrow,
// with its reason.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_resource_names_a_mailbox_of_views_types {
namespace s = ::fixy::session;
struct BoxBrand {};
struct Mailbox {
    using brand_type = BoxBrand;
    ::fixy::View<int const> note{};
};
struct Port {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::Ref<Mailbox, BoxBrand> box;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_resource_names_a_mailbox_of_views_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_resource_names_a_mailbox_of_views_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    Mailbox box{};
    auto head = s::mint_session<Proto>(ctx, Port{::fixy::to(box)});
    auto at_end = std::move(head).send(1, [](Port const& port, int&) noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        port.box->note = local.view();
        return true;
    });
    static_cast<void>(std::move(at_end).close());
    return static_cast<int>(box.note.size());
}
