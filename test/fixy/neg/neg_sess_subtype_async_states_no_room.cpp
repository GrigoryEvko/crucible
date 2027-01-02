// A channel type that states one place and no sure room.  A peer can hold places back while it waits for
// a message, so the check cannot count the place.
//
// The same pair on a channel of one place that states its sure room is the correct twin, which
// test_session_subtype_async.cpp admits.

#include <fixy/session/Subtype.h>

#include <cstddef>

namespace {

namespace s = ::fixy::session;

struct PingReq {};
struct StopReq {};
using Early = s::Send<PingReq, s::Recv<StopReq, s::End>>;
using Late = s::Recv<StopReq, s::Send<PingReq, s::End>>;

// The end of a channel whose type says nothing about the places that a peer holds back.
struct UnsureSlot {
    static constexpr std::size_t channel_capacity = 1;
};

}  // namespace

int main() {
    static_cast<void>(s::is_subtype_async_v<Early, Late, UnsureSlot>);
    return 0;
}
