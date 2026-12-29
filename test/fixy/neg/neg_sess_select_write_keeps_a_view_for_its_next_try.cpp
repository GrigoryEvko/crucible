// Negative compile test.  This file must fail to compile.
//
// The write of the word of a select is an rvalue that holds a View by value, and its
// call is not const.  The step calls the write again while there is no room, so a call
// can store a View of its own local in the write, and the next try reads it.  The select
// refuses the write at its store twin (StoringStepBody of fixy/session/Transport.h).
//
// Expected diagnostic: the deleted select, with the reason of a body that stores a
// borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <utility>

namespace neg_sess_select_write_keeps_a_view_for_its_next_try_types {
namespace s = ::fixy::session;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int count = 0;
};
using Proto = s::Select<s::End, s::End>;
}  // namespace neg_sess_select_write_keeps_a_view_for_its_next_try_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_select_write_keeps_a_view_for_its_next_try_types;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    auto picked = std::move(head).select<1>(
        [kept = ::fixy::View<int const>{}](Wire& wire, ::fixy::session::LabelWord&) mutable noexcept {
            kept = ::fixy::View<int const>{};
            ++wire.count;
            return true;
        });
    static_cast<void>(std::move(picked).close());
    return 0;
}
