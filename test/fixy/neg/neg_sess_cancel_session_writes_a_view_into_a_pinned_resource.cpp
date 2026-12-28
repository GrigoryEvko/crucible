// Negative compile test.  This file must fail to compile.
//
// A session over a Pinned object holds a reference to it, and the object stays
// with the caller after a cancel.  The cancel gives cancel_session an object
// that has a borrow slot as const (ShownResource of fixy/session/Admission.h).
// This cancel_session takes the object for writing, to put a View of its own
// array into it, so the Resource is no CancellableResource.
//
// Expected diagnostic: no cancel() for the handle, because its Resource does not
// satisfy CancellableResource.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/Pinned.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_cancel_session_writes_a_view_into_a_pinned_resource_types {
namespace s = ::fixy::session;
struct Storage : ::foundation::Pinned<Storage> {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
};
inline void cancel_session(Storage& storage) noexcept {
    ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
    Storage& second = storage;
    second.note = local.view();
}
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_cancel_session_writes_a_view_into_a_pinned_resource_types

int main() {
    using namespace neg_sess_cancel_session_writes_a_view_into_a_pinned_resource_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    Storage storage{};
    s::mint_session<Proto, s::DefaultAbandonmentPolicy, decltype(ctx), Storage&>(ctx, storage).cancel();
    return static_cast<int>(storage.note.size());
}
