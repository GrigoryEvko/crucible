// Negative compile test.  This file must fail to compile.
//
// The read of the label word of a crash session holds a View by value, and its call is not
// const.  The step calls the read again while no word is there, so a call can store a View
// of its own local in the read, and the next try reads it.  The keyed reception refuses the
// read at its store twin (StoringRead of fixy/session/Transport.h).
//
// Expected diagnostic: the deleted keyed reception of the crash handle, with the reason of a
// body that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/CrashTransport.h>
#include <fixy/session/Projection.h>

#include <foundation/effects/Ctx.h>

#include <utility>

// These types have external linkage.  The session folds their stable ids,
// and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_keyed_recv_read_keeps_a_view_for_its_next_try_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Hello {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
using Proto = s::Recv<s::Labelled<Hello, int>, s::End>;
}  // namespace neg_sess_crash_keyed_recv_read_keeps_a_view_for_its_next_try_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_keyed_recv_read_keeps_a_view_for_its_next_try_types;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle =
        s::mint_crash_session<Proto, Alice, Bob, s::ReliableSet<Bob>>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    auto at_value = std::move(handle).recv(
        [kept = ::fixy::View<int const>{}](Wire&) mutable noexcept -> ::fixy::Option<s::LabelWord> {
            kept = ::fixy::View<int const>{};
            return ::fixy::some(s::LabelWord{0U});
        });
    static_cast<void>(std::move(at_value).crash(s::CrashCause::Abort));
    return 0;
}
