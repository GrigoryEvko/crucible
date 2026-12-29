// Negative compile test.  This file must fail to compile.
//
// The read of the word of a branch of a crash session gives the word and no Option, and it
// holds a View by value.  Its shape is the defect: such a read waits inside the transport,
// where no crash is seen.  The View is correct, so the branch gives the reason of the shape
// and not the reason of a body that stores a borrow.
//
// Expected diagnostic: Crash_Read_Must_Poll of fixy/session/CrashTransport.h.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/CrashTransport.h>
#include <foundation/effects/Ctx.h>

#include <utility>

// These types have external linkage.  The session folds their stable ids,
// and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_branch_blocking_poll_with_a_view_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
struct ReadsAWord {
    ::fixy::View<int const> items{};
    s::LabelWord operator()(Wire&) const noexcept { return s::LabelWord{items.size() == 0 ? 0U : 1U}; }
};
using Proto = s::Offer<s::End, s::End>;
}  // namespace neg_sess_crash_branch_blocking_poll_with_a_view_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_branch_blocking_poll_with_a_view_types;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle =
        s::mint_crash_session<Proto, Alice, Bob, s::ReliableSet<Bob>>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    std::move(handle).branch(ReadsAWord{}, [](auto next) noexcept { static_cast<void>(std::move(next).close()); });
    return 0;
}
