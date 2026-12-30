// A lazily established channel keeps the address of its resource, and its session
// uses the resource later.
//
// Violation: the function establishes the channel of its caller with a resource of
// its own frame.  The session of the caller then uses the resource after its end.
//
// Expected diagnostic: the mark on the parameter of establish tells that the channel
// keeps the borrow, so the kind stored-borrow of the rule view-escape refuses the
// store of a borrow of the local.

#include <fixy/channels/LazyEstablishedChannel.h>

namespace channels = ::fixy::channels;
namespace s = ::fixy::session;

namespace {

struct Wire : ::foundation::Pinned<Wire> {
    int sentinel = 0;
};

using Channel = channels::LazyEstablishedChannel<s::Send<int, s::End>, Wire>;

void establish_local(Channel& channel) noexcept {
    Wire wire{};
    channel.establish(wire);
}

}  // namespace

int main() {
    Channel channel;
    establish_local(channel);
    return channel.is_established() ? 1 : 0;
}
