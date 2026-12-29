// The compile-time checks of fixy/channels/SubstrateSessionBridge.h.

#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/concurrent/ProducerPool.h>

#include <foundation/Linear.h>
#include <foundation/core/Ref.h>

namespace fixy::channels {

namespace detail::substrate_session_bridge_self_test {

namespace proto = ::fixy::session;

struct UserTag {};
struct UserBrand {};

using Spsc =
    ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::wire, int, 64, UserTag, UserBrand>;
using Mpsc = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::merge, int, 64, UserTag,
                                                     UserBrand, ::fixy::concurrent::LaneCount{2}>;

static_assert(std::is_same_v<end_for_t<Spsc, Direction::Producer>, typename Spsc::ProducerEnd>);
static_assert(std::is_same_v<end_for_t<Spsc, Direction::Consumer>, typename Spsc::ConsumerEnd>);
static_assert(std::is_same_v<end_for_t<Mpsc, Direction::Producer>, typename Mpsc::ProducerEnd>);
static_assert(std::is_same_v<end_for_t<Mpsc, Direction::Consumer>, typename Mpsc::ConsumerEnd>);

// A scope brand that the checks name, and the frame handles of the ends on
// it.  No frame door gives a handle on it.
struct CheckScope {};
using SpscProducer = ::fixy::concurrent::ProducerHandle<Spsc, CheckScope>;
using MpscConsumer = ::fixy::concurrent::ConsumerHandle<Mpsc, CheckScope>;
static_assert(FrameHandleOfDirection<SpscProducer, Spsc, Direction::Producer>);
static_assert(!FrameHandleOfDirection<SpscProducer, Spsc, Direction::Consumer>, "a producer has no other direction");
static_assert(!FrameHandleOfDirection<typename Spsc::ProducerEnd, Spsc, Direction::Producer>,
              "a session runs over a frame handle, and no code outside the frame doors holds an end");
static_assert(!FrameHandleOfDirection<SpscProducer&, Spsc, Direction::Producer>,
              "a reference to a handle is no handle");
static_assert(FrameHandleOfDirection<MpscConsumer, Mpsc, Direction::Consumer>);
static_assert(PoleOfDirection<typename Spsc::ProducerEnd, Spsc, Direction::Producer>
              && PoleOfDirection<SpscProducer, Spsc, Direction::Producer>);

// A concept that names a channel with no pool gives an answer for each pole, and no error.
template <class Pole>
concept ProducerOfTheWire = ::fixy::concurrent::ProducerPoleOf<Pole, Spsc>;
static_assert(ProducerOfTheWire<SpscProducer> && !ProducerOfTheWire<typename Spsc::ConsumerEnd>);

// The ends of a merge channel with a pool: the first producer, a late one and the consumer.
struct MergeBrand {};
template <class T>
using MergeOf = typename ::fixy::concurrent::Late<::fixy::concurrent::MergeOf<
    T, ::fixy::concurrent::LaneCells{4}, ::fixy::concurrent::LaneCount{2}>>::template channel<MergeBrand>;
using Merge = MergeOf<int>;
using LateProducer = Merge::producer_of<::fixy::concurrent::next_generation(::fixy::concurrent::Generation::first)>;
static_assert(!std::is_same_v<LateProducer, Merge::ProducerEnd>);
static_assert(FrameHandleOfDirection<Merge::ProducerEnd, Merge, Direction::Producer>
              && FrameHandleOfDirection<LateProducer, Merge, Direction::Producer>
              && FrameHandleOfDirection<Merge::ConsumerEnd, Merge, Direction::Consumer>);
static_assert(!FrameHandleOfDirection<LateProducer, Merge, Direction::Consumer>);
// The protocol of a merge channel has an exit, and that of a channel whose ends owe no close has none.
using MergeSends = proto::Loop<proto::Select<proto::Send<int, proto::Continue>, proto::End>>;
static_assert(std::is_same_v<default_proto_for_t<Merge, Direction::Producer>, MergeSends>);
static_assert(std::is_same_v<default_proto_for_t<Merge, Direction::Consumer>, proto::dual_of_t<MergeSends>>);
static_assert(std::is_same_v<proto::pole_protocol_t<LateProducer>, MergeSends>);
// A merge channel of Boxes is not in the table.
static_assert(!IsBridgeableDirection<MergeOf<::foundation::core::Box<int>>, Direction::Producer>);

static_assert(
    std::is_same_v<default_proto_for_t<Spsc, Direction::Producer>, proto::Loop<proto::Send<int, proto::Continue>>>);

// The short answer of a pole of the base is the answer of the walk of its members
// (EndsWithNoConsumer of fixy/session/Admission.h).
template <class Pole>
concept AnswersAsItsMembers =
    proto::PoleOfTheBase<Pole>
    && (proto::EndsWithNoConsumer<Pole>
        == (!::foundation::linear::LinearValue<Pole> || ::foundation::linear::DroppableLinear<Pole>));
static_assert(AnswersAsItsMembers<SpscProducer> && AnswersAsItsMembers<MpscConsumer>
              && AnswersAsItsMembers<::fixy::concurrent::ProducerHandle<Mpsc, CheckScope>>
              && AnswersAsItsMembers<::fixy::concurrent::ConsumerHandle<Spsc, CheckScope>>);
static_assert(AnswersAsItsMembers<Merge::ProducerEnd> && AnswersAsItsMembers<LateProducer>
              && AnswersAsItsMembers<Merge::ConsumerEnd>);
static_assert(proto::EndsWithNoConsumer<SpscProducer> && !proto::EndsWithNoConsumer<Merge::ConsumerEnd>);
static_assert(
    std::is_same_v<default_proto_for_t<Spsc, Direction::Consumer>, proto::Loop<proto::Recv<int, proto::Continue>>>);
static_assert(
    std::is_same_v<default_proto_for_t<Mpsc, Direction::Producer>, proto::Loop<proto::Send<int, proto::Continue>>>);
static_assert(
    std::is_same_v<default_proto_for_t<Mpsc, Direction::Consumer>, proto::Loop<proto::Recv<int, proto::Continue>>>);

// The consumer end of each channel runs the dual of its producer end.
static_assert(std::is_same_v<default_proto_for_t<Spsc, Direction::Consumer>,
                             proto::dual_of_t<default_proto_for_t<Spsc, Direction::Producer>>>);
static_assert(std::is_same_v<default_proto_for_t<Mpsc, Direction::Consumer>,
                             proto::dual_of_t<default_proto_for_t<Mpsc, Direction::Producer>>>);
static_assert(
    proto::is_dual_v<default_proto_for_t<Spsc, Direction::Producer>, default_proto_for_t<Spsc, Direction::Consumer>>);
static_assert(
    proto::is_dual_v<default_proto_for_t<Mpsc, Direction::Producer>, default_proto_for_t<Mpsc, Direction::Consumer>>);

static_assert(IsBridgeableDirection<Spsc, Direction::Producer>);
static_assert(IsBridgeableDirection<Spsc, Direction::Consumer>);
static_assert(IsBridgeableDirection<Mpsc, Direction::Producer>);
static_assert(IsBridgeableDirection<Mpsc, Direction::Consumer>);

static_assert(!IsBridgeableDirection<int, Direction::Producer>);
static_assert(!IsBridgeableDirection<int, Direction::Consumer>);
static_assert(!IsBridgeableDirection<Spsc const, Direction::Producer>, "a cv-qualified channel has no row");

// A type that names the two ends and a value type is still no channel of
// the table.
struct LooksLikeAChannel {
    using value_type = int;
    using ProducerEnd = typename Spsc::ProducerEnd;
    using ConsumerEnd = typename Spsc::ConsumerEnd;
};
static_assert(!IsBridgeableDirection<LooksLikeAChannel, Direction::Producer>);

// Each end and each frame handle of an end is a pole of its channel, and the
// table of the bridge gives each pole the protocol of its direction and the
// protocol of the other direction as its peer.  A mint of one end refuses a
// pole, and the pole door admits it.
static_assert(proto::ChannelPole<typename Spsc::ProducerEnd> && proto::ChannelPole<typename Spsc::ConsumerEnd>);
static_assert(proto::ChannelPole<SpscProducer> && proto::ChannelPole<MpscConsumer>);
static_assert(!proto::PlainSessionResource<SpscProducer>);
static_assert(!proto::PlainSessionResource<MpscConsumer>);
static_assert(std::is_same_v<proto::pole_protocol_t<SpscProducer>, default_proto_for_t<Spsc, Direction::Producer>>);
static_assert(
    std::is_same_v<proto::pole_peer_protocol_t<SpscProducer>, default_proto_for_t<Spsc, Direction::Consumer>>);
static_assert(std::is_same_v<proto::pole_protocol_t<MpscConsumer>, default_proto_for_t<Mpsc, Direction::Consumer>>);
static_assert(
    std::is_same_v<proto::pole_peer_protocol_t<MpscConsumer>, default_proto_for_t<Mpsc, Direction::Producer>>);
static_assert(
    std::is_same_v<proto::pole_protocol_t<typename Spsc::ProducerEnd>, default_proto_for_t<Spsc, Direction::Producer>>);
static_assert(proto::ChannelSidesAgree<proto::pole_protocol_t<SpscProducer>, proto::pole_peer_protocol_t<SpscProducer>,
                                       SpscProducer, SpscProducer>);

// The mint takes a frame handle of the end of its direction, by move.
using FgCtx = ::foundation::effects::Ctx<::foundation::effects::ctx_cap::Fg, ::foundation::effects::Row<>>;
static_assert(CtxFitsSubstrateSessionHandle<Spsc, Direction::Producer, FgCtx, SpscProducer>);
static_assert(!CtxFitsSubstrateSessionHandle<Spsc, Direction::Consumer, FgCtx, SpscProducer>);
static_assert(!CtxFitsSubstrateSessionHandle<Spsc, Direction::Producer, FgCtx, SpscProducer&>);

// A class that names no bridged channel is no pole of the table.
static_assert(!proto::HasPoleTable<LooksLikeAChannel>);
static_assert(!proto::HasPoleTable<int>);

}  // namespace detail::substrate_session_bridge_self_test

}  // namespace fixy::channels
