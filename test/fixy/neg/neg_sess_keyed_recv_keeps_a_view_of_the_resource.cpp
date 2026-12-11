// Negative compile test.  This file must fail to compile.
//
// A keyed receive lends the Resource to the read of its label word for one
// call.  This read keeps a View of the words of the Resource in an Option
// that it captures by reference, so the View outlives the step.  The keyed
// receive refuses the read at its store twin (StoringBody of
// foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted keyed receive, with the reason of a body
// that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>

#include <cstddef>
#include <utility>

// These types have external linkage, because the label word is the stable
// id of the label key.
namespace neg_sess_keyed_recv_keeps_a_view_of_the_resource_types {
namespace s = ::fixy::session;
struct Hello {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedArray<int, 4> words{};
};
using Proto = s::Recv<s::Labelled<Hello, int>, s::End>;
}  // namespace neg_sess_keyed_recv_keeps_a_view_of_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_keyed_recv_keeps_a_view_of_the_resource_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    ::fixy::Option<::fixy::View<int const, 4>> kept{};
    auto at_value = std::move(head).recv([&kept](Wire& wire) noexcept -> ::fixy::Option<::fixy::session::LabelWord> {
        Wire const& lent = wire;
        kept = ::fixy::some(lent.words.view());
        return ::fixy::some(::fixy::session::LabelWord{0});
    });
    std::move(at_value).detach(s::detach_reason::TestInstrumentation{});
    return kept.is_some() ? 1 : 0;
}
