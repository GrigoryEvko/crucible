// Negative compile test.  This file must fail to compile.
//
// The Resource names a CallRef that takes a View, and the callback of the
// caller keeps the View.  This read hands it a View of its own array, and the
// caller would read it after the array ended.  The mint refuses a Resource that
// reaches an erased object (KeepsNoLentBorrow of fixy/session/Admission.h).
//
// Expected diagnostic: the deleted mint of a Resource that can keep a borrow,
// with the erased object in its reason.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_resource_hands_a_view_to_a_callback_types {
namespace s = ::fixy::session;
using Note = ::fixy::View<int const>;
using Callback = ::fixy::CallRef<void(Note) noexcept>;
struct Port {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    Callback const& on_note;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Recv<int, s::End>;
}  // namespace neg_sess_resource_hands_a_view_to_a_callback_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_resource_hands_a_view_to_a_callback_types;
    const auto ctx = ::foundation::effects::testing::foreground();
    Note kept{};
    auto keep = [&kept](Note note) noexcept {
        Note const second = note;
        kept = second;
    };
    Callback const on_note{keep};
    auto head = s::mint_session<Proto>(ctx, Port{.on_note = on_note});
    auto [value, at_end] = std::move(head).recv([](Port const& port) noexcept -> ::fixy::Option<int> {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        port.on_note(local.view());
        return ::fixy::some(1);
    });
    static_cast<void>(std::move(at_end).close());
    return static_cast<int>(kept.size()) + value;
}
