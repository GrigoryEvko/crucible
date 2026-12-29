// Negative compile test.  This file must fail to compile.
//
// The read of a receive is an rvalue that holds a View by value, and its call is not
// const.  The step calls the read again while nothing is there, so a call can store a
// View of its own local in the read, and the next try reads it.  The receive refuses the
// read at its store twin (StoringStepBody of fixy/session/Transport.h).
//
// Expected diagnostic: the deleted receive, with the reason of a body that stores a
// borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <utility>

namespace neg_sess_recv_read_keeps_a_view_for_its_next_try_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int count = 0;
};
using Proto = s::Recv<int, s::End>;
}  // namespace neg_sess_recv_read_keeps_a_view_for_its_next_try_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_recv_read_keeps_a_view_for_its_next_try_types;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    auto [value, at_end] =
        std::move(head).recv([kept = ::fixy::View<int const>{}](Wire& wire) mutable noexcept -> ::fixy::Option<int> {
            kept = ::fixy::View<int const>{};
            ++wire.count;
            return ::fixy::some(1);
        });
    static_cast<void>(std::move(at_end).close());
    return value;
}
