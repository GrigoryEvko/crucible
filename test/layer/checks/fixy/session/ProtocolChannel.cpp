// The compile-time checks of fixy/session/ProtocolChannel.h: the lines that a protocol gets,
// and the shape of the pole of a side.

#include <fixy/session/ProtocolChannel.h>

#include <fixy/session/Delegate.h>
#include <fixy/session/Projection.h>

#include <foundation/Transfer.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace fixy::session::protocol_channel_checks {

struct Body {};

template <typename Proto>
using LinesOf = typename detail::ChannelLinesOf<Proto>::type;

// A dialog gets the wire of turns, and each other protocol gets rings.
using Dialog = Loop<Select<Send<std::uint64_t, Recv<std::uint32_t, Continue>>, End>>;
using Pairs = Loop<Send<std::uint64_t, Send<std::uint64_t, Recv<std::uint32_t, Continue>>>>;
using Stream = Loop<Send<std::uint64_t, Continue>>;
static_assert(std::meta::template_of(std::meta::dealias(^^LinesOf<Dialog>)) == ^^detail::TurnChannelLines);
static_assert(std::meta::template_of(std::meta::dealias(^^LinesOf<dual_of_t<Dialog>>)) == ^^detail::TurnChannelLines);
static_assert(std::meta::template_of(std::meta::dealias(^^LinesOf<Pairs>)) == ^^detail::RingChannelLines);
static_assert(std::meta::template_of(std::meta::dealias(^^LinesOf<Stream>)) == ^^detail::RingChannelLines);

// The capacity of a ring: the bound of the protocol, a stream for a direction with no bound,
// and none for a direction with no message.
static_assert(detail::ring_capacity_of<std::uint64_t>(MessageBound{2}) == 2);
static_assert(detail::ring_capacity_of<std::uint64_t>(MessageBound{5}) == 8);
static_assert(detail::ring_capacity_of<std::uint64_t>(MessageBound::none()) == kMostStreamItems);
static_assert(detail::ring_capacity_of<std::byte[1024]>(MessageBound::none()) == kStreamBytes / 1024);
static_assert(detail::ring_capacity_of<void>(MessageBound{}) == 0);

// The channel carries plain values.  It carries no endpoint of a session.
static_assert(ChannelCarriesProtocol<Dialog> && ChannelCarriesProtocol<Pairs> && ChannelCarriesProtocol<Stream>);
static_assert(!ChannelCarriesProtocol<Delegate<Send<int, End>, End>>);

// A pole is one reference to the home of its side.  It moves, and it does not copy.
using Channel = ProtocolChannel<Dialog, ^^Body, ^^Body>;
using SelfPole = typename Channel::self_home::pole_type;
static_assert(sizeof(SelfPole) == 8 && std::is_nothrow_move_constructible_v<SelfPole>
              && !std::is_copy_constructible_v<SelfPole> && !std::is_default_constructible_v<SelfPole>);
static_assert(ChannelPole<SelfPole> && HasPoleTable<SelfPole>);
// The other side of the channel wakes a pole that waits for a message.  It wakes a pole that
// waits for room only when the pole sends a stream.
using StreamChannel = ProtocolChannel<Stream, ^^Body, ^^Body>;
static_assert(detail::WakesItsReader<SelfPole> && !detail::WakesItsReader<Channel>);
static_assert(!detail::WakesItsWriter<SelfPole> && !detail::WakesItsWriter<Channel>);
static_assert(detail::WakesItsWriter<typename StreamChannel::self_home::pole_type>
              && !detail::WakesItsWriter<typename StreamChannel::peer_home::pole_type>);
static_assert(std::is_same_v<pole_protocol_t<SelfPole>, Dialog>
              && std::is_same_v<pole_peer_protocol_t<SelfPole>, dual_of_t<Dialog>>);

// Two threads hold borrows of the channel and one holds its home, so neither moves.  The home
// and its pole stay on the thread of the side.  Only a holder of the key of the session mints
// builds a home, so the check of the synchronized channel reads the home as a proof.
using SelfHome = typename Channel::self_home;
static_assert(!std::is_move_constructible_v<Channel> && !std::is_move_constructible_v<SelfHome>);
static_assert(::foundation::transfer::Synchronized<Channel>);
static_assert(!::foundation::transfer::Shareable<SelfHome> && !::foundation::transfer::Sendable<SelfPole>);
static_assert(std::is_constructible_v<SelfHome, SessionOpenKey const&, Channel&>
              && !std::is_constructible_v<SelfHome, Channel&> && !std::is_default_constructible_v<SessionOpenKey>);

}  // namespace fixy::session::protocol_channel_checks
