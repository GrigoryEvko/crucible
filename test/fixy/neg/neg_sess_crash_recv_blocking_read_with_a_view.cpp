// Negative compile test.  This file must fail to compile.
//
// The read of a reception of a crash session gives the value and no Option, and it holds a
// View by value.  Its shape is the defect: such a read waits inside the transport, where
// no crash is seen.  The View is correct, so the reception gives the reason of the shape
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
namespace neg_sess_crash_recv_blocking_read_with_a_view_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
struct ReadsACount {
    ::fixy::View<int const> items{};
    int operator()(Wire&) const noexcept { return items.size() == 0 ? 1 : 2; }
};
using Proto = s::Recv<int, s::End>;
}  // namespace neg_sess_crash_recv_blocking_read_with_a_view_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_recv_blocking_read_with_a_view_types;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle =
        s::mint_crash_session<Proto, Alice, Bob, s::ReliableSet<Bob>>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    auto [value, at_end] = std::move(handle).recv(ReadsACount{});
    static_cast<void>(std::move(at_end).close());
    return value;
}
