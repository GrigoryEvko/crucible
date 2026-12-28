// Negative compile test.  This file must fail to compile.
//
// A session over a Pinned object holds a reference to it, and the object stays
// with the caller.  A step lends such an object to its transport as const when
// it has a borrow slot (LentResource of fixy/session/Admission.h).  This write
// takes the object for writing, to put a View of its own array into it, so the
// send refuses the shape of the write.
//
// Expected diagnostic: the deleted send of a value, with the reason of a write
// of another shape and the way out for a Resource with a borrow slot.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/Pinned.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_send_writes_a_view_into_a_pinned_resource_types {
namespace s = ::fixy::session;
struct Storage : ::foundation::Pinned<Storage> {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_send_writes_a_view_into_a_pinned_resource_types

int main() {
    namespace s = ::fixy::session;
    using neg_sess_send_writes_a_view_into_a_pinned_resource_types::Proto;
    using neg_sess_send_writes_a_view_into_a_pinned_resource_types::Storage;
    const auto ctx = ::foundation::effects::testing::foreground();
    Storage storage{};
    auto head = s::mint_session<Proto, s::DefaultAbandonmentPolicy, decltype(ctx), Storage&>(ctx, storage);
    auto at_end = std::move(head).send(1, [](Storage& lent, int&) noexcept {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        Storage& second = lent;
        second.note = local.view();
        return true;
    });
    static_cast<void>(std::move(at_end).close());
    return static_cast<int>(storage.note.size());
}
