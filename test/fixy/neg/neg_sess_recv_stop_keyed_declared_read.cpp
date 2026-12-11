// Negative compile test.  This file must fail to compile.
//
// A keyed receive with a stop test tests the stop before each try of a
// polling read of the label word.  A declared read waits inside its call,
// where no stop test runs, so the stop would never stop the wait.  The
// receive refuses the declared read.
//
// Expected diagnostic: the deleted twin of the keyed receive with a stop
// test names the shape of the read.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>
#include <fixy/session/Watch.h>

#include <cstddef>
#include <utility>

namespace neg_sess_recv_stop_keyed_declared_read_types {
struct Carol {};
struct Ping {};
struct Box {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::session::LabelWord word{};
};
struct WaitForWord {
    ::fixy::session::LabelWord operator()(Box& box, ::fixy::session::watch::wait_scope&) const noexcept {
        return box.word;
    }
};
struct NeverStop {
    bool operator()() const noexcept { return false; }
};
}  // namespace neg_sess_recv_stop_keyed_declared_read_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_recv_stop_keyed_declared_read_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<s::Recv<s::PeerMsg<Carol, Ping, int>, s::End>>(ctx, Box{});
    auto result = s::HandleFactory::recv(std::move(head), WaitForWord{}, NeverStop{});
    static_cast<void>(result);
    return 0;
}
