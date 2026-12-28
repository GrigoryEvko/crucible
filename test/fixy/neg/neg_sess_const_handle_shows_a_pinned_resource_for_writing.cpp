// Negative compile test.  This file must fail to compile.
//
// A const handle shows its Resource as const, also when the session holds the
// object by reference.  This code takes a Pinned object from a const handle for
// writing, to put a View of an array of an inner scope into it, so the reference
// does not bind.
//
// Expected diagnostic: a reference to an object that is not const, bound to the
// const object that the handle shows.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/Pinned.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_const_handle_shows_a_pinned_resource_for_writing_types {
namespace s = ::fixy::session;
struct Storage : ::foundation::Pinned<Storage> {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_const_handle_shows_a_pinned_resource_for_writing_types

int main() {
    using namespace neg_sess_const_handle_shows_a_pinned_resource_for_writing_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    Storage storage{};
    auto head = s::mint_session<Proto, s::DefaultAbandonmentPolicy, decltype(ctx), Storage&>(ctx, storage);
    {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        auto const& shown = head;
        Storage& second = shown.resource();
        second.note = local.view();
    }
    std::move(head).detach(s::detach_reason::TestInstrumentation{});
    return static_cast<int>(storage.note.size());
}
