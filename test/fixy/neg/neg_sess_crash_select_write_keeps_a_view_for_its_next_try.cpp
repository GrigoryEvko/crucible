// Negative compile test.  This file must fail to compile.
//
// The write of the label of a select of a crash session holds a View by value, and its call
// is not const.  The step calls the write again while there is no room, so a call can store
// a View of its own local in the write, and the next try reads it.  The select refuses the
// write at its store twin (StoringWrite of fixy/session/Transport.h).
//
// Expected diagnostic: the deleted select of the crash handle, with the reason of a body
// that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/CrashTransport.h>

#include <foundation/effects/Ctx.h>

#include <utility>

// These types have external linkage.  The session folds their stable ids,
// and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_select_write_keeps_a_view_for_its_next_try_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
using Proto = s::Select<s::End, s::End>;
}  // namespace neg_sess_crash_select_write_keeps_a_view_for_its_next_try_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_select_write_keeps_a_view_for_its_next_try_types;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle =
        s::mint_crash_session<Proto, Alice, Bob, s::ReliableSet<Bob>>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    auto picked =
        std::move(handle).select<1>([kept = ::fixy::View<int const>{}](Wire&, s::LabelWord&) mutable noexcept {
            kept = ::fixy::View<int const>{};
            return true;
        });
    static_cast<void>(std::move(picked).close());
    return 0;
}
