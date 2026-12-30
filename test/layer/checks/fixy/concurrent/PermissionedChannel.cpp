// The compile-time checks of fixy/concurrent/PermissionedChannel.h.

#include <fixy/concurrent/PermissionedChannel.h>

#include <fixy/concurrent/HandleTraits.h>

namespace fixy::concurrent {

namespace detail::channel_self_test {

using channel_witness::WitnessTag;
using channel_witness::WitnessBrand;

// A channel names its form, its tag and a brand of one root.  A channel that
// omits the tag or the brand names no type, and no channel is on the erased
// brand or on a type that is not a brand.
template <
    template <ChannelForm F, ChannelValue, std::size_t, typename, ::foundation::brand::IsFreshBrand, LaneCount... L>
        requires LanesFitForm<F, L...>
    class Channel,
    ChannelForm Form, typename... TagAndBrand>
    concept NamesAChannelOf = requires { typename Channel<Form, int, 8, TagAndBrand...>; };
static_assert(NamesAChannelOf<PermissionedChannel, ChannelForm::wire, WitnessTag, WitnessBrand>);
static_assert(NamesAChannelOf<PermissionedChannel, ChannelForm::pool, WitnessTag, WitnessBrand>);
static_assert(!NamesAChannelOf<PermissionedChannel, ChannelForm::wire>);
static_assert(!NamesAChannelOf<PermissionedChannel, ChannelForm::wire, WitnessTag>);
static_assert(!NamesAChannelOf<PermissionedChannel, ChannelForm::wire, WitnessTag, ::foundation::brand::DefaultBrand>);
static_assert(!NamesAChannelOf<PermissionedChannel, ChannelForm::pool, WitnessTag, ::foundation::brand::DefaultBrand>);
static_assert(!NamesAChannelOf<PermissionedChannel, ChannelForm::wire, WitnessTag, int>);

// The lanes form and the merge form name the count of their lanes after the
// brand, and only they name a count.  The count of a merge bounds its live
// producer handles, so it has no default.  A merge on the erased brand names
// no type, as a wire does not.
template <ChannelForm Form, typename Brand, LaneCount... Lanes>
concept NamesACountedChannelOn = requires { typename PermissionedChannel<Form, int, 8, WitnessTag, Brand, Lanes...>; };
template <ChannelForm Form, LaneCount... Lanes>
concept NamesALanesChannelOf = NamesACountedChannelOn<Form, WitnessBrand, Lanes...>;
static_assert(NamesALanesChannelOf<ChannelForm::lanes, LaneCount{3}>);
static_assert(!NamesALanesChannelOf<ChannelForm::lanes>);
static_assert(!NamesALanesChannelOf<ChannelForm::wire, LaneCount{1}>);
static_assert(!NamesALanesChannelOf<ChannelForm::pool, LaneCount{2}>);
static_assert(NamesALanesChannelOf<ChannelForm::merge, LaneCount{2}>);
static_assert(!NamesALanesChannelOf<ChannelForm::merge>);
static_assert(!NamesACountedChannelOn<ChannelForm::merge, ::foundation::brand::DefaultBrand, LaneCount{2}>);

using Wire = PermissionedChannel<ChannelForm::wire, int, 8, WitnessTag, WitnessBrand>;
using Merge = PermissionedChannel<ChannelForm::merge, int, 8, WitnessTag, WitnessBrand, LaneCount{2}>;
using Lanes = PermissionedChannel<ChannelForm::lanes, int, 8, WitnessTag, WitnessBrand, LaneCount{3}>;
using Pool = PermissionedChannel<ChannelForm::pool, int, 8, WitnessTag, WitnessBrand>;

// Each form states its facts as a part that holds items: its places, its sides, the order of
// the ends, and what its consumer holds back.  A full channel refuses, and the producer keeps
// the item.
using ::foundation::alloc::EndOrder;
using ::foundation::alloc::FullAnswer;
using ::foundation::alloc::PlaceFacts;
using ::foundation::alloc::SideCount;
using ::foundation::alloc::StatesPlaces;
static_assert(StatesPlaces<Wire> && StatesPlaces<Merge> && StatesPlaces<Lanes> && StatesPlaces<Pool>);
[[nodiscard]] consteval bool has_facts(PlaceFacts facts, std::size_t places, std::size_t held, SideCount starters,
                                       SideCount enders, EndOrder order) noexcept {
    return facts.places.raw() == places && facts.held_by_ender.raw() == held && facts.held_by_starter.raw() == 0
        && facts.kept_empty.raw() == 0 && facts.starters == starters && facts.enders == enders && facts.order == order
        && facts.when_full == FullAnswer::refuses;
}
static_assert(has_facts(Wire::place_facts(), 8, Wire::ring_type::visit_bound, SideCount::one, SideCount::one,
                        EndOrder::first_in_first_out));
static_assert(has_facts(Merge::place_facts(), 16, 1, SideCount::many, SideCount::one, EndOrder::first_in_first_out));
static_assert(has_facts(Lanes::place_facts(), 24, 3, SideCount::many, SideCount::one, EndOrder::first_in_first_out));
static_assert(has_facts(Pool::place_facts(), 8, 0, SideCount::many, SideCount::many, EndOrder::none));
// The ring of a stream holds the items of one line more than its capacity.
struct[[= item_stream{}]] StreamTag {};
using Stream = PermissionedChannel<ChannelForm::wire, std::uint64_t, 64, StreamTag, WitnessBrand>;
static_assert(Stream::place_facts().places.raw() == Stream::ring_type::most_items
              && Stream::place_facts().places.raw() > Stream::channel_capacity);

// The pool form: a pool of shares on each side.  Its consumer end holds a
// share of the consumer pool, so it is not linear, and it has no release door
// and no wait.  Its pop takes the tag of Nondet, as the pop of a merge does.
// It opens with the two roots, and no default constructor builds it.
static_assert(
    std::is_same_v<channel_t<int, 8, ::foundation::permissions::Permission<Pool::whole_tag, WitnessBrand>>, Pool>);
static_assert(Pool::channel_form == ChannelForm::pool && Pool::ConsumerEnd::channel_form == ChannelForm::pool);
static_assert(!::foundation::linear::is_linear_type(^^Pool::ProducerEnd));
static_assert(!::foundation::linear::is_linear_type(^^Pool::ConsumerEnd));
static_assert(is_producer_handle_v<Pool::ProducerEnd> && is_merge_consumer_handle_v<Pool::ConsumerEnd>);
static_assert(!std::is_default_constructible_v<Pool>);
static_assert(std::is_constructible_v<Pool, ::foundation::permissions::Permission<Pool::producer_tag, WitnessBrand>&&,
                                      ::foundation::permissions::Permission<Pool::consumer_tag, WitnessBrand>&&>);
template <typename End>
concept HasRelease = requires(End&& end) { static_cast<End&&>(end).release(); };
static_assert(HasRelease<Merge::ConsumerEnd> && !HasRelease<Pool::ConsumerEnd>);
static_assert(PooledProducerChannel<Pool> && PooledProducerChannel<Merge> && !PooledProducerChannel<Wire>);
static_assert(PooledConsumerChannel<Pool> && !PooledConsumerChannel<Merge>);

// The alias reads the form, the tag and the brand off the root, and takes the
// count of the lanes after it.  The tags hold the form, so the forms of one
// user tag are distinct tag types.
static_assert(
    std::is_same_v<channel_t<int, 8, ::foundation::permissions::Permission<Wire::whole_tag, WitnessBrand>>, Wire>);
static_assert(
    std::is_same_v<
        channel_t<int, 8, ::foundation::permissions::Permission<Merge::whole_tag, WitnessBrand>, LaneCount{2}>, Merge>);
static_assert(
    std::is_same_v<
        channel_t<int, 8, ::foundation::permissions::Permission<Lanes::whole_tag, WitnessBrand>, LaneCount{3}>, Lanes>);
static_assert(!std::is_same_v<Wire::producer_tag, Merge::producer_tag>);
static_assert(!std::is_same_v<Merge::producer_tag, Lanes::producer_tag>);
static_assert(Wire::channel_form == ChannelForm::wire && Merge::ConsumerEnd::channel_form == ChannelForm::merge);
static_assert(Lanes::channel_form == ChannelForm::lanes && Lanes::ProducerEnd::channel_form == ChannelForm::lanes);

// A scope brand that the checks name.  No frame door gives a handle on it,
// because a frame door takes its scope brand from the call.
struct CheckScope {};
template <typename Channel>
using CheckProducer = ProducerHandle<Channel, CheckScope>;
template <typename Channel>
using CheckConsumer = ConsumerHandle<Channel, CheckScope>;

// The member alias templates name the handles of the frame doors, and two
// scope brands give two handle types.
struct OtherScope {};
static_assert(std::is_same_v<Wire::producer_handle<CheckScope>, CheckProducer<Wire>>);
static_assert(std::is_same_v<Merge::consumer_handle<CheckScope>, CheckConsumer<Merge>>);
static_assert(!std::is_same_v<Wire::producer_handle<CheckScope>, Wire::producer_handle<OtherScope>>);
static_assert(std::is_same_v<CheckProducer<Lanes>::scope_type, CheckScope>);

// A channel of another brand is another type, and so is each end.
struct OtherBrand {};
using OtherWire = PermissionedChannel<ChannelForm::wire, int, 8, WitnessTag, OtherBrand>;
static_assert(!std::is_same_v<Wire, OtherWire>);
static_assert(!std::is_same_v<Wire::ProducerEnd::channel_type, OtherWire::ConsumerEnd::channel_type>);
// An assignment would drop the token of the target end or handle.
static_assert(!std::is_move_assignable_v<Wire::ProducerEnd> && !std::is_move_assignable_v<Wire::ConsumerEnd>);
static_assert(!std::is_move_assignable_v<Merge::ProducerEnd> && !std::is_move_assignable_v<Merge::ConsumerEnd>);
static_assert(!std::is_move_assignable_v<Lanes::ProducerEnd> && !std::is_move_assignable_v<Lanes::ConsumerEnd>);
static_assert(!std::is_move_assignable_v<CheckProducer<Wire>> && !std::is_move_assignable_v<CheckConsumer<Wire>>);
static_assert(!std::is_copy_constructible_v<CheckProducer<Merge>>
              && std::is_move_constructible_v<CheckProducer<Merge>>);

// No code outside the frame doors builds an end or a handle: the key of the
// frame doors has no public constructor and does not copy, the constructor of
// a handle is private, and the ends have no public constructor either.  The
// key is no trivially copyable class, so no byte route builds one.
static_assert(!std::is_default_constructible_v<ChannelFrameKey> && !std::is_copy_constructible_v<ChannelFrameKey>);
static_assert(!std::is_trivially_copyable_v<ChannelFrameKey>);
static_assert(!std::is_constructible_v<CheckProducer<Wire>, Wire::ProducerEnd&&>);
static_assert(!std::is_constructible_v<CheckConsumer<Merge>, Merge::ConsumerEnd&&>);
static_assert(!std::is_constructible_v<Wire::ProducerEnd, Wire&,
                                       ::foundation::permissions::Permission<Wire::producer_tag, WitnessBrand>&&>);
template <typename Channel>
concept OpensAnEndWithNoKey = requires(
    Channel& channel, ::foundation::permissions::Permission<typename Channel::producer_tag, WitnessBrand>&& token) {
    channel.producer(std::move(token));
};
static_assert(!OpensAnEndWithNoKey<Wire>);

// The wire producer is linear, and the producer of a merge or of a lane ends
// at the end of its scope, where its pool share goes back.  The producer of a
// merge holds the lease of its lane, which is not linear, and its end gives
// the lane back (fixy/concurrent/MergeRing.h).  Each handle has
// the linearity of its end, and it marks its own end, so the drop door ends
// it (foundation/Linear.h).
static_assert(::foundation::linear::is_linear_type(^^Wire::ProducerEnd));
static_assert(!::foundation::linear::is_linear_type(^^Merge::ProducerEnd));
static_assert(!::foundation::linear::is_linear_type(^^Lanes::ProducerEnd));
// The lease of the lane of a merge producer is affine: it does not copy, it
// moves, and its destructor is its one release.  So it is not linear, and the
// producer end that holds it stays not linear.
using MergeLaneLease = Merge::ring_type::LaneLease;
static_assert(!::foundation::linear::is_linear_type(^^MergeLaneLease) && !std::is_copy_constructible_v<MergeLaneLease>
              && !std::is_copy_assignable_v<MergeLaneLease> && std::is_nothrow_move_constructible_v<MergeLaneLease>);
static_assert(::foundation::linear::is_linear_type(^^Merge::ConsumerEnd));
static_assert(::foundation::linear::is_linear_type(^^Lanes::ConsumerEnd));
static_assert(::foundation::linear::is_linear_type(^^CheckProducer<Wire>));
static_assert(!::foundation::linear::is_linear_type(^^CheckProducer<Merge>));
static_assert(::foundation::linear::is_linear_type(^^CheckConsumer<Lanes>));
static_assert(::foundation::linear::DroppableLinear<CheckProducer<Wire>>);
static_assert(::foundation::linear::DroppableLinear<CheckConsumer<Merge>>);

// The token and the claim of an end take no byte.  An end of a wire is its
// binding of one pointer and the position of its side.  The ring of a merge and
// the ring of lanes keep the position of the consumer, so that end is one
// pointer.  A merge producer holds its pool share beside the binding.  A handle
// adds no byte to its end.
static_assert(sizeof(Wire::ProducerEnd) == sizeof(void*) + sizeof(Wire::ring_type::ProducerPosition));
static_assert(sizeof(Wire::ConsumerEnd) == sizeof(void*) + sizeof(Wire::ring_type::ConsumerPosition));
static_assert(sizeof(Merge::ConsumerEnd) == sizeof(void*));
static_assert(sizeof(Lanes::ConsumerEnd) == sizeof(void*));
static_assert(sizeof(CheckProducer<Wire>) == sizeof(Wire::ProducerEnd));
static_assert(sizeof(CheckProducer<Merge>) == sizeof(Merge::ProducerEnd));
static_assert(sizeof(CheckConsumer<Lanes>) == sizeof(Lanes::ConsumerEnd));

// The pool of a merge is the one door of its producer root, and no default
// constructor builds a merge channel with an empty pool.  A wire starts with
// no handle.
static_assert(std::is_default_constructible_v<Wire>);
static_assert(!std::is_default_constructible_v<Merge>);
static_assert(!std::is_default_constructible_v<Lanes>);

// Each end and each handle is the pole of its role, with one pop and one
// push.  The pop of a merge takes the tag of Nondet, and the pop of a lanes
// channel takes none, because its order is a function of the items of its
// lanes.
static_assert(is_producer_handle_v<Wire::ProducerEnd> && is_producer_handle_v<Merge::ProducerEnd>);
static_assert(is_producer_handle_v<Lanes::ProducerEnd>);
static_assert(is_consumer_handle_v<Wire::ConsumerEnd> && !is_merge_consumer_handle_v<Wire::ConsumerEnd>);
static_assert(is_merge_consumer_handle_v<Merge::ConsumerEnd>);
static_assert(is_consumer_handle_v<Lanes::ConsumerEnd> && !is_merge_consumer_handle_v<Lanes::ConsumerEnd>);
static_assert(std::is_same_v<producer_handle_value_t<Merge::ProducerEnd>, int>
              && std::is_same_v<consumer_handle_value_t<Wire::ConsumerEnd>, int>);
static_assert(is_producer_handle_v<CheckProducer<Wire>> && is_producer_handle_v<CheckProducer<Lanes>>);
static_assert(is_merge_consumer_handle_v<CheckConsumer<Merge>> && is_consumer_handle_v<CheckConsumer<Wire>>);
static_assert(std::is_same_v<producer_handle_value_t<CheckProducer<Merge>>, int>);
static_assert(ProducerPoleOf<Wire::ProducerEnd, Wire> && ProducerPoleOf<CheckProducer<Wire>, Wire>);
static_assert(ConsumerPoleOf<CheckConsumer<Merge>, Merge> && !ConsumerPoleOf<CheckProducer<Merge>, Merge>);
static_assert(FrameProducerHandleOf<CheckProducer<Wire>, Wire> && !FrameProducerHandleOf<Wire::ProducerEnd, Wire>);

// The scoped access gives the ring to its body in each form.  A wire takes the
// whole at the door of the channel.  The access of a merge and of a lanes
// channel is a door of the lease of the producer root, which holds its
// channel, with the consumer token: a whole would hold no identity of the
// pool.  The access door of a pooled channel takes a closed proof that no
// code mints, so it takes no call.  Only the pooled forms have a pool, so only
// they have the doors that give a lease.
template <typename Channel>
concept GivesRecombinedAccess = requires(
    Channel& channel, ::foundation::permissions::Permission<typename Channel::whole_tag, WitnessBrand>&& whole) {
    channel.with_recombined_access(std::move(whole), [](typename Channel::RecombinedRing&) noexcept {});
};
template <typename Channel>
concept GivesLeasedAccess =
    requires(typename Channel::ProducerLease& lease,
             ::foundation::permissions::Permission<typename Channel::consumer_tag, WitnessBrand>&& consumer) {
        lease.with_recombined_access(std::move(consumer), [](typename Channel::RecombinedRing&) noexcept {});
    };
template <typename Channel>
concept HasRootDoors = requires(Channel& channel, ::foundation::effects::cap::Nondet nondet) {
    channel.try_withdraw_producer_root(nondet);
};
static_assert(GivesRecombinedAccess<Wire> && !GivesRecombinedAccess<Merge> && !GivesRecombinedAccess<Lanes>);
static_assert(GivesLeasedAccess<Merge> && GivesLeasedAccess<Lanes>);
static_assert(HasRootDoors<Merge> && HasRootDoors<Lanes> && !HasRootDoors<Wire>);
static_assert(
    std::is_same_v<Wire::recombined_token, ::foundation::permissions::Permission<Wire::whole_tag, WitnessBrand>>);
static_assert(std::is_same_v<Merge::recombined_token, Merge::UnmintedWhole>
              && std::is_same_v<Lanes::recombined_token, Lanes::UnmintedWhole>);
static_assert(!std::is_default_constructible_v<Merge::UnmintedWhole>
              && !std::is_copy_constructible_v<Merge::UnmintedWhole>);

// The lease is the one door of the producer root out of the pool: it is
// linear, its deposit consumes it, it does not copy, and an assignment does
// not end it.  Only the channel builds one.  It holds the lease of the pool
// and a binding of its channel.  Its claim of a drain and its access take the
// lease by reference, so no door takes a temporary lease.
static_assert(::foundation::linear::is_linear_type(^^Merge::ProducerLease));
static_assert(!std::is_copy_constructible_v<Merge::ProducerLease> && std::is_move_constructible_v<Merge::ProducerLease>
              && !std::is_move_assignable_v<Merge::ProducerLease>);
static_assert(!std::is_constructible_v<Merge::ProducerLease, Merge&,
                                       ::foundation::permissions::ExclusiveLease<Merge::producer_tag, WitnessBrand>&&>);
static_assert(sizeof(Merge::ProducerLease)
              == sizeof(::foundation::permissions::ExclusiveLease<Merge::producer_tag, WitnessBrand>) + sizeof(void*));
template <typename Channel>
concept ClaimsDrainOfATemporaryLease =
    requires(typename Channel::ProducerLease&& lease) { std::move(lease).claim_drain(); };
static_assert(!ClaimsDrainOfATemporaryLease<Merge>);

// A producer door that the arguments open, with a body that takes the handle.
// The arguments come as their types say: an rvalue for a type with no
// reference, and an lvalue for an lvalue reference.
template <typename... Arguments>
concept OpensAProducer = requires(Arguments&&... arguments) {
    with_producer(static_cast<Arguments&&>(arguments)..., [](auto /*producer*/) noexcept {});
};
using Nondet = ::foundation::effects::cap::Nondet;

// The producer door of a lanes channel takes the token of a lane by move and
// no channel, so a token opens only the channel that it names.  No door takes
// a channel and a token, or a lane index, or a token that the caller keeps.
static_assert(OpensAProducer<Nondet, Lanes::LaneToken> && !OpensAProducer<Nondet, Lanes::LaneToken&>);
static_assert(!OpensAProducer<Lanes&, Nondet, Lanes::LaneToken> && !OpensAProducer<Lanes&, Nondet, Lanes::lane_index>);
// The pool of a lanes channel refuses a lend while its root is out, so the
// door gives the token back in its refusal.
static_assert(LaneLendCanRefuse<Lanes::LaneToken>);

// A token is linear, does not copy and is no target of an assignment, and
// only the channel builds one: one set from the mint, and one from a drain.
// It holds the binding of its channel and the proof of its lane.
static_assert(::foundation::linear::is_linear_type(^^Lanes::LaneToken));
static_assert(!std::is_copy_constructible_v<Lanes::LaneToken> && !std::is_move_assignable_v<Lanes::LaneToken>
              && std::is_nothrow_move_constructible_v<Lanes::LaneToken>);
static_assert(!std::is_constructible_v<Lanes::LaneToken, Lanes&, Lanes::lane_index>);
static_assert(sizeof(Lanes::LaneToken) == 2 * sizeof(void*));
static_assert(std::is_same_v<lane_tokens_t<Lanes>,
                             ::foundation::core::Record<Lanes::LaneToken, Lanes::LaneToken, Lanes::LaneToken>>);
// A lanes channel comes only from mint_lanes_channel with its first set: no
// constructor takes the producer root alone, and no code builds the key.
static_assert(
    !std::is_constructible_v<Lanes, ::foundation::permissions::Permission<Lanes::producer_tag, WitnessBrand>&&>);
static_assert(
    std::is_constructible_v<Merge, ::foundation::permissions::Permission<Merge::producer_tag, WitnessBrand>&&>);
static_assert(!std::is_default_constructible_v<LanesBuildKey<Lanes>>
              && !std::is_copy_constructible_v<LanesBuildKey<Lanes>>);
static_assert(LanesChannelOfParts<Lanes> && !LanesChannelOfParts<Merge> && !LanesChannelOfParts<Wire>);
// The parts of the mint do not copy or move, and each part leaves through a
// door that names the parts: the channel by reference, and the first set in
// an Option.
static_assert(!std::is_move_constructible_v<LanesChannelParts<Lanes>>
              && !std::is_copy_constructible_v<LanesChannelParts<Lanes>>);
static_assert(std::is_same_v<decltype(std::declval<LanesChannelParts<Lanes>&>().channel()), Lanes&>);
static_assert(std::is_same_v<decltype(std::declval<LanesChannelParts<Lanes>&>().take_lanes()),
                             ::foundation::core::Option<lane_tokens_t<Lanes>>>);

// The lend of a producer share and the withdraw of the producer root read the
// schedule, so each pooled door takes the tag of Nondet, and a call with no
// tag finds no door.
template <typename Channel>
concept WithdrawsRootWithNoTag = requires(Channel& channel) { channel.try_withdraw_producer_root(); };
static_assert(OpensAProducer<Merge&, Nondet> && !OpensAProducer<Merge&> && !OpensAProducer<Lanes&>);
static_assert(!WithdrawsRootWithNoTag<Merge> && !WithdrawsRootWithNoTag<Lanes>);

// A push of the recombined access of a merge claims a lane for the push, and
// the claim reads the schedule, so the push takes the tag of Nondet.  A
// producer of a merge names the lane that its claim took.
template <typename Channel>
concept PushesInAccessWithNoTag =
    requires(typename Channel::RecombinedRing& ring, int const& item) { ring.try_push(item); };
template <typename Channel>
concept PushesInAccessWithTag =
    requires(typename Channel::RecombinedRing& ring, Nondet nondet, int const& item) { ring.try_push(nondet, item); };
template <typename End>
concept NamesItsLane = requires(End const& end) { end.lane(); };
static_assert(PushesInAccessWithTag<Merge> && !PushesInAccessWithNoTag<Merge>);
static_assert(PushesInAccessWithNoTag<Wire> && !PushesInAccessWithTag<Wire>);
static_assert(NamesItsLane<Merge::ProducerEnd> && NamesItsLane<Lanes::ProducerEnd> && !NamesItsLane<Wire::ProducerEnd>);
static_assert(std::is_same_v<decltype(std::declval<Merge::ProducerEnd const&>().lane()), Merge::lane_index>);

// The claim of a drain of a pooled form is a door of the lease of the
// producer root, which proves that no producer handle lives.  A wire claims
// at the door of the channel.  The channel of a pooled form has no claim door
// that takes a lease, so no claim takes the lease of another channel of its
// type.  Only a pooled form takes its root at rest, for an owner with no tag.
template <typename Channel>
concept ClaimsDrainWithNoRoot = requires(Channel& channel) { channel.claim_drain(); };
template <typename Channel>
concept ClaimsDrainWithLease = requires(typename Channel::ProducerLease& lease) { lease.claim_drain(); };
template <typename Channel>
concept ClaimsDrainOfTheChannelWithALease =
    requires(Channel& channel, typename Channel::ProducerLease& lease) { channel.claim_drain(lease); };
template <typename Channel>
concept ClaimsRootAtRest = requires(Channel& channel) { channel.claim_producer_root_at_rest(); };
// The drain and the recombined access borrow their body, so a body that
// holds a linear value by value finds no door.  The gate is a constraint and
// no deleted twin: the door check of foundation/Transfer.h finds no
// specialization of a deleted member template for its probe body, and
// Synchronized<Wire>, <Merge> and <Lanes> hold below.  The drain of a ring of
// lanes has the same gate.
struct PlainDrop {
    void operator()(int /*item*/) const noexcept {}
};
struct LinearDrop {
    ::foundation::permissions::Permission<Wire::producer_tag, WitnessBrand> held;
    void operator()(int /*item*/) const noexcept {}
};
struct PlainAccess {
    void operator()(Wire::RecombinedRing& /*ring*/) const noexcept {}
};
struct LinearAccess {
    ::foundation::permissions::Permission<Wire::producer_tag, WitnessBrand> held;
    void operator()(Wire::RecombinedRing& /*ring*/) const noexcept {}
};
template <class Channel, class Drop>
concept DrainsWith = requires(typename Channel::DrainClaim& claim, Drop&& drop) { claim.drain(std::move(drop)); };
template <class Channel, class Body>
concept AccessesWith = requires(Channel& channel, typename Channel::recombined_token&& token, Body&& body) {
    channel.with_recombined_access(std::move(token), std::move(body));
};
template <class Ring, class Drop>
concept DrainsRingWith = requires(Ring& ring, typename Ring::ConsumerProof const& proof, Drop&& drop) {
    ring.drain(proof, std::move(drop));
};
static_assert(DrainsWith<Wire, PlainDrop> && !DrainsWith<Wire, LinearDrop>);
static_assert(DrainsWith<Lanes, PlainDrop> && !DrainsWith<Lanes, LinearDrop>);
static_assert(AccessesWith<Wire, PlainAccess> && !AccessesWith<Wire, LinearAccess>);
static_assert(DrainsRingWith<Lanes::ring_type, PlainDrop> && !DrainsRingWith<Lanes::ring_type, LinearDrop>);

// A batch receive can call its body for two runs of cells.  So a body that can keep a
// View of a run for its next call is no body of a batch, and one that counts is one.
template <class Held>
struct ChangesWhatItHolds {
    Held held{};
    void operator()(::foundation::core::View<int const> /*run*/) noexcept { held = Held{}; }
};
static_assert(!BatchBody<ChangesWhatItHolds<::foundation::core::View<int const>>, int>);
static_assert(BatchBody<ChangesWhatItHolds<int>, int>);

// Each item of a drain is a temporary of the door, the index of a lane that
// freed gets is a local of the ring, and the ring of a recombined access lives
// in the frame of the access.  So each door refuses a callable that takes that
// value by reference and captures by reference an Option of a View, which the
// caller reads after the call.  The same callable with a reference to a count
// passes.  A drop that takes its item by value gets a copy, so it passes too
// (LentArmStoresNoBorrow of foundation/core/Choice.h).  One receive can call freed
// for each lane, so the gate of freed reads no parameter, and it refuses each
// callable that can keep a borrow for its next call (LaneFreedCall of
// fixy/concurrent/LaneRing.h).
using KeptView = ::foundation::core::Option<::foundation::core::View<int const>>;
template <class Kept>
struct KeepsItemByReference {
    Kept& kept;
    void operator()(int const& /*item*/) const noexcept {}
};
template <class Kept>
struct KeepsItemByValue {
    Kept& kept;
    void operator()(int /*item*/) const noexcept {}
};
template <class Kept>
struct KeepsLaneByReference {
    Kept& kept;
    void operator()(Lanes::lane_index const& /*lane*/) const noexcept {}
};
template <class Kept>
struct KeepsLaneByValue {
    Kept& kept;
    void operator()(Lanes::lane_index /*lane*/) const noexcept {}
};
template <class Kept>
struct KeepsAccess {
    Kept& kept;
    void operator()(Wire::RecombinedRing& /*ring*/) const noexcept {}
};
template <class Ring, class Freed>
concept RingReceivesFreeing = requires(Ring& ring, typename Ring::ConsumerProof const& proof, Freed&& freed) {
    ring.try_receive_freeing(proof, std::move(freed));
};
template <class Ring, class Freed>
concept RingAsksNextReady = requires(Ring& ring, typename Ring::ConsumerProof const& proof, Freed&& freed) {
    ring.is_next_ready(proof, std::move(freed));
};
static_assert(!DrainsWith<Wire, KeepsItemByReference<KeptView>> && DrainsWith<Wire, KeepsItemByReference<int>>
              && DrainsWith<Wire, KeepsItemByValue<KeptView>>);
static_assert(!DrainsWith<Lanes, KeepsItemByReference<KeptView>> && DrainsWith<Lanes, KeepsItemByReference<int>>);
static_assert(!DrainsRingWith<Lanes::ring_type, KeepsItemByReference<KeptView>>
              && DrainsRingWith<Lanes::ring_type, KeepsItemByReference<int>>
              && DrainsRingWith<Lanes::ring_type, KeepsItemByValue<KeptView>>);
static_assert(!RingReceivesFreeing<Lanes::ring_type, KeepsLaneByReference<KeptView>>
              && RingReceivesFreeing<Lanes::ring_type, KeepsLaneByReference<int>>
              && !RingReceivesFreeing<Lanes::ring_type, KeepsLaneByValue<KeptView>>
              && RingReceivesFreeing<Lanes::ring_type, KeepsLaneByValue<int>>);
static_assert(!RingAsksNextReady<Lanes::ring_type, KeepsLaneByReference<KeptView>>
              && RingAsksNextReady<Lanes::ring_type, KeepsLaneByReference<int>>
              && !RingAsksNextReady<Lanes::ring_type, KeepsLaneByValue<KeptView>>
              && RingAsksNextReady<Lanes::ring_type, KeepsLaneByValue<int>>);

// The memory of a freed between its calls.  A View that the call can write keeps a local
// of the call, so each ring refuses it, also behind a const call.  A callable that counts
// passes, and so does one that reads a View through a const call.
[[maybe_unused]] inline auto keep_a_view_of_its_own() noexcept {
    return [kept = ::foundation::core::View<int const>{}](auto) mutable noexcept {
        kept = ::foundation::core::View<int const>{};
    };
}
[[maybe_unused]] inline auto count_the_lanes() noexcept {
    return [count = 0](auto) mutable noexcept { ++count; };
}
struct WritesAMutableView {
    mutable ::foundation::core::View<int const> kept{};
    void operator()(auto /*lane*/) const noexcept { kept = ::foundation::core::View<int const>{}; }
};
struct ReadsAView {
    ::foundation::core::View<int const> seen{};
    void operator()(auto /*lane*/) const noexcept { static_cast<void>(seen.size()); }
};
using LaneAt = Lanes::lane_index;
static_assert(!LaneFreedCall<decltype(keep_a_view_of_its_own()), LaneAt> && !LaneFreedCall<WritesAMutableView, LaneAt>);
static_assert(LaneFreedCall<decltype(count_the_lanes()), LaneAt> && LaneFreedCall<ReadsAView, LaneAt>);
static_assert(!MergeFreedCall<decltype(keep_a_view_of_its_own()), LaneAt>
              && !MergeFreedCall<WritesAMutableView, LaneAt>);
static_assert(MergeFreedCall<decltype(count_the_lanes()), LaneAt> && MergeFreedCall<ReadsAView, LaneAt>);
static_assert(!AccessesWith<Wire, KeepsAccess<KeptView>> && AccessesWith<Wire, KeepsAccess<int>>);

// A door can end a body that it did not call at end_unrun_body of
// foundation/Linear.h when the body holds no linear value, or each linear
// value that it holds states its own end.  A Permission states its own end,
// and an Option of a Permission does not.  A lend door gives a body that
// holds a linear value and no borrow back in the error of its result, and it
// ends each other body.  So it takes a body with an Option of a Permission
// and no borrow, and it refuses a borrowing body that holds one.
struct LendBodyWithToken {
    ::foundation::permissions::Permission<Wire::producer_tag, WitnessBrand> held;
    void operator()(auto /*producer*/) && noexcept {}
};
struct LendBodyWithOptionalToken {
    ::foundation::core::Option<::foundation::permissions::Permission<Wire::producer_tag, WitnessBrand>> held;
    void operator()(auto /*producer*/) && noexcept {}
};
struct BorrowingLendBodyWithOptionalToken {
    ::foundation::core::Option<::foundation::permissions::Permission<Wire::producer_tag, WitnessBrand>> held;
    int& seen;
    void operator()(auto /*producer*/) && noexcept {}
};
template <class Channel, class Body>
concept LendsProducerWith = requires(Channel& channel, ::foundation::effects::cap::Nondet nondet, Body&& body) {
    with_producer(channel, nondet, std::move(body));
};
static_assert(HandleLendFrameBody<PlainDrop> && HandleLendFrameBody<LendBodyWithToken>);
static_assert(!HandleLendFrameBody<LendBodyWithOptionalToken>);
static_assert(LendsProducerWith<Merge, LendBodyWithToken> && LendsProducerWith<Merge, LendBodyWithOptionalToken>
              && !LendsProducerWith<Merge, BorrowingLendBodyWithOptionalToken>);
static_assert(
    std::same_as<detail::lend_result_t<LendBodyWithOptionalToken, void>,
                 ::foundation::core::Result<::foundation::core::Unit, RefusedLend<LendBodyWithOptionalToken>>>);
static_assert(std::same_as<detail::lend_result_t<PlainDrop, int>, ::foundation::core::Option<int>>);

// A body that gives its producer handle back as its result, or a closure that
// holds the handle, would carry the handle and its lane out of the frame.  The
// gate of the producer door of a merge refuses each one by its result: the
// body that gives nothing back lends, and the handle is no FrameResult of its
// scope (foundation/core/Choice.h).  GCC writes no note of that gate for the
// handle of a channel that names a count of lanes, so the fixtures
// neg_merge_frame_result_* name the door, and this check holds the reason.
struct ReturnsTheHandle {
    auto operator()(auto producer) && noexcept { return producer; }
};
struct ReturnsAClosureOfTheHandle {
    auto operator()(auto producer) && noexcept {
        return [held = static_cast<decltype(producer)&&>(producer)]() mutable noexcept { return held.try_push(7); };
    }
};
static_assert(!LendsProducerWith<Merge, ReturnsTheHandle> && !LendsProducerWith<Merge, ReturnsAClosureOfTheHandle>);
static_assert(!::foundation::core::FrameResult<CheckProducer<Merge>, CheckScope>);

static_assert(ClaimsDrainWithNoRoot<Wire> && !ClaimsDrainWithNoRoot<Merge> && !ClaimsDrainWithNoRoot<Lanes>);
static_assert(ClaimsDrainWithLease<Merge> && ClaimsDrainWithLease<Lanes>);
static_assert(!ClaimsDrainOfTheChannelWithALease<Merge> && !ClaimsDrainOfTheChannelWithALease<Lanes>);
static_assert(!ClaimsRootAtRest<Wire> && ClaimsRootAtRest<Merge> && ClaimsRootAtRest<Lanes>);

// Each end and each handle states the capacity of its channel, so a check of
// the waits reads it from the type of the handle.  A lanes channel and a merge
// hold the capacity of each lane times the count of their lanes.
static_assert(Wire::ProducerEnd::channel_capacity == 8 && Wire::ConsumerEnd::channel_capacity == 8);
static_assert(Merge::ProducerEnd::channel_capacity == 16 && Merge::ConsumerEnd::channel_capacity == 16);
static_assert(Lanes::ProducerEnd::channel_capacity == 24 && Lanes::ConsumerEnd::channel_capacity == 24);
static_assert(CheckProducer<Lanes>::channel_capacity == 24 && CheckConsumer<Wire>::channel_capacity == 8);
using WideWire = PermissionedChannel<ChannelForm::wire, int, 64, WitnessTag, OtherBrand>;
static_assert(WideWire::ProducerEnd::channel_capacity == WideWire::channel_capacity
              && WideWire::ConsumerEnd::channel_capacity == 64);

// Two threads write a channel at the same time through its handles, so a
// handle moves to another thread, also beside its sender, as the value of a
// body or a stage.  A handle borrows its channel, which can end before a pop
// on another thread, so a handle is no value of a channel.
static_assert(::foundation::transfer::Synchronized<Wire> && ::foundation::transfer::Synchronized<Merge>
              && ::foundation::transfer::Synchronized<Lanes>);
static_assert(::foundation::transfer::Sendable<Merge::ProducerEnd>
              && ::foundation::transfer::SendableBeside<Merge::ProducerEnd>
              && !::foundation::transfer::SendableOwned<Merge::ProducerEnd>);
static_assert(::foundation::transfer::Sendable<Wire::ConsumerEnd>
              && !::foundation::transfer::SendableOwned<Wire::ConsumerEnd>);
static_assert(::foundation::transfer::Sendable<CheckProducer<Merge>>
              && ::foundation::transfer::SendableBeside<CheckProducer<Merge>>
              && !::foundation::transfer::SendableOwned<CheckProducer<Merge>>);
static_assert(::foundation::transfer::Sendable<CheckConsumer<Wire>>
              && !::foundation::transfer::SendableOwned<CheckConsumer<Wire>>);

// The answers of a receive: the item of a pop or the reason for none, and the Option of an answer.
using ::foundation::core::none;
using ::foundation::core::OneOf;
using ::foundation::core::Option;
using ::foundation::core::some;
static_assert(received_or<RingEmpty>(some(4)) == Received<int>{4});
static_assert(received_or<RingEmpty>(Option<int>{none}) == Received<int>{RingEmpty{}});
static_assert(received_or<StreamEnded>(Option<int>{none}) == Received<int>{StreamEnded{}});
static_assert(item_of(Received<int>{4}) == some(4) && item_of(Received<int>{RingEmpty{}}).is_none());
static_assert(item_before_the_end(OneOf<int, StreamEnded>{4}) == some(4));
static_assert(item_before_the_end(OneOf<int, StreamEnded>{StreamEnded{}}).is_none());

// The batch receive visits the ring, reads the roster after a visit that found
// no item, and visits the ring one last time after a close.  A script gives the
// count of each visit and the state of the roster, so each order of the pushes
// and of the close stands here with no thread.
struct ScriptedRoster {
    bool is_closed_now = false;
    [[nodiscard]] constexpr bool is_closed() const noexcept { return is_closed_now; }
};
// The answer of a receive, and the visits.
struct ScriptedReceive {
    Received<std::size_t> answer{RingEmpty{}};
    std::size_t visits = 0;
    [[nodiscard]] friend constexpr bool operator==(ScriptedReceive const&, ScriptedReceive const&) noexcept = default;
};
[[nodiscard]] consteval ScriptedReceive receive_by_script(std::size_t first, ScriptedRoster roster,
                                                          std::size_t second) noexcept {
    ScriptedReceive seen{};
    seen.answer = receive_batch_from_(roster, [&seen, first, second]() noexcept {
        ++seen.visits;
        return seen.visits == 1 ? first : second;
    });
    return seen;
}
inline constexpr ScriptedRoster open_roster{.is_closed_now = false};
inline constexpr ScriptedRoster closed_roster{.is_closed_now = true};
// Items before the close: the first visit gives them, and it reads no roster.
static_assert(receive_by_script(3, closed_roster, 9) == ScriptedReceive{.answer = std::size_t{3}, .visits = 1});
static_assert(receive_by_script(3, open_roster, 9) == ScriptedReceive{.answer = std::size_t{3}, .visits = 1});
// Items that came between the first visit and the close.
static_assert(receive_by_script(0, closed_roster, 2) == ScriptedReceive{.answer = std::size_t{2}, .visits = 2});
// The end of the stream, and an empty ring with a live producer.
static_assert(receive_by_script(0, closed_roster, 0) == ScriptedReceive{.answer = StreamEnded{}, .visits = 2});
static_assert(receive_by_script(0, open_roster, 9) == ScriptedReceive{.answer = RingEmpty{}, .visits = 1});

}  // namespace detail::channel_self_test

}  // namespace fixy::concurrent
