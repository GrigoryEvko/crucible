// Negative compile test.  This file must fail to compile.
//
// A step lends a Resource that has a borrow slot to its transport as const
// (LentResource of fixy/session/Admission.h).  This read is generic, so it takes
// the Resource in each form.  It gets the const form, and its write of a View of
// its own array into the Resource does not compile.
//
// Expected diagnostic: the assignment of the const View of the Resource, in the
// body of the read.

#include <fixy/Core.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_recv_writes_a_view_into_the_resource_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::View<int const> note{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Proto = s::Recv<int, s::End>;
}  // namespace neg_sess_recv_writes_a_view_into_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using neg_sess_recv_writes_a_view_into_the_resource_types::Proto;
    using neg_sess_recv_writes_a_view_into_the_resource_types::Wire;
    const auto ctx = ::foundation::effects::testing::foreground();
    auto [value, at_end] = s::mint_session<Proto>(ctx, Wire{}).recv([](auto& wire) noexcept -> ::fixy::Option<int> {
        ::fixy::FixedArray<int, 4> const local{7, 7, 7, 7};
        auto& second = wire;
        second.note = local.view();
        return ::fixy::some(1);
    });
    Wire const back = std::move(at_end).close();
    return static_cast<int>(back.note.size()) + value;
}
