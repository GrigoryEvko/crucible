// The one call to ::socket is a private member of SocketDoor, and its
// one friend is fixy::net::mint_socket.  A direct call to the door is
// refused, also with a key of socket from a context that admits the call.

#include <fixy/Ctx.h>
#include <fixy/os/Socket.h>

int main() {
    const fixy::TestRunnerCtx ctx{foundation::effects::testing::test()};
    [[maybe_unused]] auto opened = fixy::net::SocketDoor::open_<fixy::net::socket_kind::NetlinkRoute>(
        fixy::mint_grant_key<fixy::atom::syscall::SyscallId::socket>(ctx));
    return 0;
}
