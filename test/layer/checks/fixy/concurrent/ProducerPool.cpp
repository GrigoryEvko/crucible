// The compile-time checks of fixy/concurrent/ProducerPool.h.  The two channels give the pool its
// doors, so the checks read it through them.

#include <fixy/concurrent/ProducerPool.h>

#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent::detail::producer_pool_checks {

namespace eff = ::foundation::effects;

using WaitCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

struct CheckBrand final {};
using Item = std::uint64_t;
using BoxItem = ::foundation::core::Box<Item>;
template <class T>
using PlainOf = MergeOf<T, LaneCells{64}, LaneCount{8}>;
template <class T>
using ParkedOf = ParkedMergeOf<T, LaneCells{64}, LaneCount{8}>;
template <class Shape>
using ChannelOf = typename Shape::template channel<CheckBrand>;
using PlainChannel = ChannelOf<Late<PlainOf<Item>>>;
using BoxChannel = ChannelOf<Late<PlainOf<BoxItem>>>;
using ParkedChannel = ChannelOf<Late<ParkedOf<Item>>>;
using ParkedBoxChannel = ChannelOf<Late<ParkedOf<BoxItem>>>;

// Code can name a pool, its proof and a late producer before the channel is complete (the object of
// a scope of fixy/concurrent/SlotScope.h).  Each brand has one channel that nothing completed.
template <int Which>
struct FreshBrand final {};
template <int Which>
using FreshPlain = MergeChannel<Item, LaneCells{64}, LaneCount{8}, FreshBrand<Which>, Joins::while_a_pool_lives>;
template <int Which>
using FreshParked = ParkedMergeChannel<Item, LaneCells{64}, LaneCount{8}, FreshBrand<Which>, Joins::while_a_pool_lives>;
static_assert(sizeof(ProducerPool<FreshPlain<0>, Generation::first>) == 8);
static_assert(sizeof(ProducersAtRest<ProducerPool<FreshPlain<1>, Generation::first>>) == 8);
static_assert(sizeof(MergeProducer<FreshPlain<2>, next_generation(Generation::first), FreshBrand<2>>) == 40);
static_assert(sizeof(ProducerPool<FreshParked<0>, Generation::first>) == 16);
static_assert(sizeof(ParkedMergeProducer<FreshParked<1>, next_generation(Generation::first), FreshBrand<1>>) == 64);

// A pool and the proof of its withdrawal are linear and owe a consume, the drop door does not end
// them, and a thread can own them.
template <class Right>
inline constexpr bool is_one_right =
    ::foundation::linear::is_linear_v<Right> && ::foundation::linear::owes_consume_at_end(^^Right)
    && !::foundation::linear::DroppableLinear<Right> && ::fixy::thread::ThreadRight<Right>
    && !std::is_copy_constructible_v<Right> && !std::is_move_assignable_v<Right>;
template <class Channel>
inline constexpr bool gives_one_pool =
    is_one_right<typename Channel::PoolEnd> && is_one_right<typename Channel::PoolEnd::AtRest>
    && is_one_right<typename Channel::PoolEnd::Child>;
static_assert(gives_one_pool<PlainChannel> && gives_one_pool<BoxChannel>);
static_assert(gives_one_pool<ParkedChannel> && gives_one_pool<ParkedBoxChannel>);

// Only a pool that the caller gives up closes, and it gives its proof.  The close of a pool of a
// parked channel takes a context, because it can wake the consumer.
template <class Pool>
concept ClosesPlain = requires(Pool pool) {
    { static_cast<Pool>(pool).close() } -> std::same_as<::foundation::EndProof<std::remove_cvref_t<Pool>>>;
};
template <class Pool>
concept ClosesParked = requires(Pool pool, WaitCtx const& ctx) {
    { static_cast<Pool>(pool).close(ctx) } -> std::same_as<::foundation::EndProof<std::remove_cvref_t<Pool>>>;
};
using PlainPool = PlainChannel::PoolEnd;
using ParkedPool = ParkedChannel::PoolEnd;
static_assert(ClosesPlain<PlainPool&&> && !ClosesPlain<PlainPool&> && !ClosesParked<PlainPool&&>);
static_assert(ClosesParked<ParkedPool&&> && !ClosesParked<ParkedPool&> && !ClosesPlain<ParkedPool&&>);

// A split and an open add one generation, so no pool gives an end of its own type, and no proof of
// a later end is its own proof (the generations).
template <class Pool>
inline constexpr bool gives_later_ends =
    !std::same_as<Pool, typename Pool::Child> && !std::same_as<Pool, typename Pool::Child::Child>
    && !std::same_as<typename Pool::Producer, typename Pool::Child::Producer>
    && !std::same_as<typename Pool::Producer, typename Pool::channel_type::ProducerEnd>;
static_assert(gives_later_ends<PlainPool> && gives_later_ends<BoxChannel::PoolEnd>);
static_assert(gives_later_ends<ParkedPool> && gives_later_ends<ParkedBoxChannel::PoolEnd>);

// The proof of a withdrawal receives through a named proof and the consumer of its channel, and it
// gives an item or Drained.
template <class AtRest, class Consumer, class Given>
concept ReceivesAtRest = requires(AtRest rest, Consumer& consumer, Given const& given) {
    static_cast<AtRest>(rest).receive(consumer, given);
};
template <class Channel, class Given>
using AnswerAtRest = decltype(std::declval<typename Channel::PoolEnd::AtRest&>().receive(
    std::declval<typename Channel::ConsumerEnd&>(), std::declval<Given const&>()));
using Nondet = eff::cap::Nondet;
static_assert(std::same_as<AnswerAtRest<PlainChannel, Nondet>, ::foundation::core::OneOf<Item, Drained>>);
static_assert(std::same_as<AnswerAtRest<ParkedBoxChannel, WaitCtx>, ::foundation::core::OneOf<BoxItem, Drained>>);
static_assert(ReceivesAtRest<PlainPool::AtRest&, PlainChannel::ConsumerEnd, Nondet>);
static_assert(!ReceivesAtRest<PlainPool::AtRest&&, PlainChannel::ConsumerEnd, Nondet>);
static_assert(!ReceivesAtRest<PlainPool::AtRest&, BoxChannel::ConsumerEnd, Nondet>);
static_assert(!ReceivesAtRest<ParkedPool::AtRest&, ParkedChannel::ConsumerEnd, Nondet>);

// No caller makes the proof of a withdrawal from a pool.
static_assert(!std::is_constructible_v<PlainPool::AtRest, PlainPool>
              && !std::is_constructible_v<ParkedPool::AtRest, ParkedPool>);

// A pool holds its channel, and the pool of a parked channel also holds the inner pool.  A producer
// of a channel with a pool holds the index of its lane beside its other parts.
static_assert(sizeof(PlainPool) == 8 && sizeof(PlainPool::AtRest) == 8 && sizeof(ParkedPool) == 16);
static_assert(sizeof(PlainChannel::ProducerEnd) == 40 && sizeof(BoxChannel::ProducerEnd) == 40);
static_assert(sizeof(ParkedChannel::ProducerEnd) == 64);
// The set of the free lanes stands on one line of its own.
static_assert(sizeof(PlainChannel) == sizeof(ChannelOf<PlainOf<Item>>) + 64);
static_assert(sizeof(ParkedChannel) == sizeof(ChannelOf<ParkedOf<Item>>) + 64);
static_assert(::foundation::transfer::Synchronized<PlainChannel>
              && ::foundation::transfer::Synchronized<ParkedChannel>);

// The count of the first producers has a lane for each of them, and a channel has at least one lane.
using Count = JoinCount<LaneCount{8}>;
template <std::int64_t First, std::int64_t Lanes>
concept HasACount = requires { Count::constant<First, Lanes>(); };
static_assert(HasACount<0, 1> && HasACount<8, 8> && HasACount<2, 5>);
static_assert(!HasACount<0, 0> && !HasACount<3, 2> && !HasACount<1, 9> && !HasACount<-1, 1>);
static_assert(Count::check(0, 1).is_some() && Count::check(8, 8).is_some());
static_assert(Count::check(0, 0).is_none() && Count::check(3, 2).is_none() && Count::check(1, 9).is_none());
static_assert(Count::check(2, 5).expect("the counts fit").first().raw() == 2
              && Count::check(2, 5).expect("the counts fit").lanes().raw() == 5);

// Only a shape that states the parts of a pool has a late form.
static_assert(ShapeWithPool<PlainOf<Item>> && ShapeWithPool<ParkedOf<BoxItem>> && !ShapeWithPool<Late<PlainOf<Item>>>);

}  // namespace fixy::concurrent::detail::producer_pool_checks
