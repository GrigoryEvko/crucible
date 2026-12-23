// The compile-time checks of fixy/channels/Endpoint.h.

#include <fixy/channels/Endpoint.h>

namespace fixy::channels {

namespace detail::endpoint_self_test {

namespace proto = ::fixy::session;

using endpoint_witness::UserTag;
using endpoint_witness::UserBrand;
using SmallSpsc =
    ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::wire, int, 64, UserTag, UserBrand>;
using SmallMpsc = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::merge, int, 64, UserTag,
                                                          UserBrand, ::fixy::concurrent::LaneCount{2}>;
using endpoint_witness::FgCtx;
// A scope brand that the checks name.  An endpoint holds a frame handle of the
// end of its direction, on the scope brand of its frame.
struct CheckScope {};
using SpscProducer = ::fixy::concurrent::ProducerHandle<SmallSpsc, CheckScope>;
using SpscConsumer = ::fixy::concurrent::ConsumerHandle<SmallSpsc, CheckScope>;
using MpscProducer = ::fixy::concurrent::ProducerHandle<SmallMpsc, CheckScope>;
using ProdEp = Endpoint<SmallSpsc, Direction::Producer, FgCtx, SpscProducer>;
using ConsEp = Endpoint<SmallSpsc, Direction::Consumer, FgCtx, SpscConsumer>;
using MpscProdEp = Endpoint<SmallMpsc, Direction::Producer, FgCtx, MpscProducer>;

static_assert(std::is_same_v<typename ProdEp::handle_type, SpscProducer>);
static_assert(std::is_same_v<typename ConsEp::handle_type, SpscConsumer>);
static_assert(std::is_same_v<typename MpscProdEp::handle_type, MpscProducer>);

// An endpoint takes a frame handle of the end of its direction, and no end
// and no handle of the other direction.
template <class Handle>
concept NamesProducerEndpointOver = requires { typename Endpoint<SmallSpsc, Direction::Producer, FgCtx, Handle>; };
static_assert(NamesProducerEndpointOver<SpscProducer>);
static_assert(!NamesProducerEndpointOver<SpscConsumer>);
static_assert(!NamesProducerEndpointOver<typename SmallSpsc::ProducerEnd>);
static_assert(CtxFitsEndpointHandle<SmallSpsc, Direction::Producer, FgCtx, SpscProducer>
              && !CtxFitsEndpointHandle<SmallSpsc, Direction::Producer, FgCtx, SpscProducer&>);
static_assert(std::is_same_v<typename ProdEp::value_type, int>);
static_assert(std::is_same_v<typename ProdEp::user_tag, UserTag>);
static_assert(std::is_same_v<typename ProdEp::ctx_type, FgCtx>);
static_assert(std::is_same_v<typename ProdEp::proto_type, proto::Loop<proto::Send<int, proto::Continue>>>);

// Head line, tail line and the cell line, as the handle states.
static_assert(ProdEp::per_call_working_set == 192);

static_assert(!std::is_copy_constructible_v<ProdEp>);
static_assert(!std::is_copy_assignable_v<ProdEp>);
static_assert(std::is_move_constructible_v<ProdEp>);
static_assert(!std::is_move_assignable_v<ProdEp>);
static_assert(std::is_nothrow_move_constructible_v<ProdEp>);

// The context of an endpoint takes no byte: an endpoint has the size of its
// handle.  An endpoint of a wire is one pointer to its channel and the two
// counts of the position of its side (fixy/concurrent/SpscRing.h), 24 bytes.
static_assert(sizeof(ProdEp) == sizeof(SpscProducer), "an endpoint holds its handle and no byte beside it");
static_assert(sizeof(ConsEp) == sizeof(SpscConsumer), "an endpoint holds its handle and no byte beside it");
static_assert(sizeof(MpscProdEp) == sizeof(MpscProducer), "an endpoint holds its handle and no byte beside it");
static_assert(sizeof(ProdEp) == sizeof(void*) + 2 * sizeof(std::uint64_t));
static_assert(sizeof(ConsEp) == sizeof(void*) + 2 * sizeof(std::uint64_t));

// The size decides no register pass.  The move of an endpoint empties its source
// and its end gives the role back, so both run code.  The calling convention then
// passes an endpoint by its address at each size, one pointer too.  A call that
// does not inline reads the position there, and with a position in the ring it
// would read the line of the ring.
static_assert(!std::is_trivially_move_constructible_v<ProdEp> && !std::is_trivially_destructible_v<ProdEp>);
static_assert(!std::is_trivially_move_constructible_v<ConsEp> && !std::is_trivially_destructible_v<ConsEp>);

}  // namespace detail::endpoint_self_test

}  // namespace fixy::channels
