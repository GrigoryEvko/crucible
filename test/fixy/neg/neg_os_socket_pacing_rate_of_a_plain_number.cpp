// The pacing rate of a socket is a rate in bytes per second (PacingRate of
// fixy/os/Socket.h).  A plain number converts to no rate, so a call cannot
// give a count of bits or a time in its place.

#include <fixy/os/Socket.h>

namespace eff = foundation::effects;
namespace net = fixy::net;

namespace {
using SocketCtx =
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
}  // namespace

int main() {
    SocketCtx ctx{eff::testing::test()};
    net::SocketHandle<net::socket_kind::TcpStream> const socket{};
    [[maybe_unused]] auto set = net::set_max_pacing_rate(ctx, socket.ref(), 1000000);
    return 0;
}
