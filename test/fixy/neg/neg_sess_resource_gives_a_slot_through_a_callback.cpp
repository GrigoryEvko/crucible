// Negative compile test.  This file must fail to compile.
//
// The Resource names a CallRef that gives a slot of the caller.  The type of a
// CallRef does not show the slot behind it.  A write could call it and put a View
// of its own array into the slot, and the caller would read it after the array
// ended.  The mint reads only the types and refuses a Resource that reaches an
// erased object (KeepsNoLentBorrow of fixy/session/Admission.h), so this write
// stores nothing.
//
// Expected diagnostic: the deleted mint of a Resource that can keep a borrow,
// with the erased object in its reason.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_resource_gives_a_slot_through_a_callback_types {
namespace s = ::fixy::session;
struct Slot {
    ::fixy::View<int const> note{};
};
using Where = ::fixy::CallRef<Slot&() noexcept>;
struct Port {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    Where const& where;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Send<int, s::End>;
}  // namespace neg_sess_resource_gives_a_slot_through_a_callback_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_resource_gives_a_slot_through_a_callback_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    Slot kept{};
    auto place = [&kept]() noexcept -> Slot& { return kept; };
    Where const where{place};
    auto head = s::mint_session<Proto>(ctx, Port{.where = where});
    auto at_end = std::move(head).send(1, [](Port const&, int&) noexcept { return true; });
    static_cast<void>(std::move(at_end).close());
    return static_cast<int>(kept.note.size());
}
