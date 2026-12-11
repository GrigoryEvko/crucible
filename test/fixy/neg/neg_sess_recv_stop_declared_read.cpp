// Negative compile test.  This file must fail to compile.
//
// A receive with a stop test tests the stop before each try of a polling
// read.  A declared read waits inside its call, where no stop test runs, so
// the stop would never stop the wait.  The receive refuses the declared read.
//
// Expected diagnostic: the deleted twin of the receive with a stop test
// names the shape of the read.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Watch.h>

#include <utility>

namespace neg_sess_recv_stop_declared_read_types {
struct Box {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int value = 0;
};
struct WaitForValue {
    int operator()(Box& box, ::fixy::session::watch::wait_scope&) const noexcept { return box.value; }
};
struct NeverStop {
    bool operator()() const noexcept { return false; }
};
}  // namespace neg_sess_recv_stop_declared_read_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_recv_stop_declared_read_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<s::Recv<int, s::End>>(ctx, Box{});
    auto result = s::HandleFactory::recv(std::move(head), WaitForValue{}, NeverStop{});
    static_cast<void>(result);
    return 0;
}
