// Negative compile test.  This file must fail to compile.
//
// A receive lends the Resource to its read for one call.  This read keeps a
// View of the words of the Resource in an Option that it captures by
// reference, so the View outlives the step.  The receive refuses the read at
// its store twin (StoringBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted receive, with the reason of a body that
// stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <utility>

namespace neg_sess_recv_read_keeps_a_view_of_the_resource_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedArray<int, 4> words{};
};
using Proto = s::Recv<int, s::End>;
}  // namespace neg_sess_recv_read_keeps_a_view_of_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_recv_read_keeps_a_view_of_the_resource_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    ::fixy::Option<::fixy::View<int const, 4>> kept{};
    auto [value, at_end] = std::move(head).recv([&kept](Wire& wire) noexcept -> ::fixy::Option<int> {
        Wire const& lent = wire;
        kept = ::fixy::some(lent.words.view());
        return ::fixy::some(1);
    });
    (void)std::move(at_end).close();
    return kept.is_some() ? value : 0;
}
