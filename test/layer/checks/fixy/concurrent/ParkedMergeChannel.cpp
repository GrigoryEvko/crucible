// The compile-time checks of fixy/concurrent/ParkedMergeChannel.h.

#include <fixy/concurrent/ParkedMergeChannel.h>

#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::detail::parked_merge_checks {

namespace eff = ::foundation::effects;

// The context of a thread that can park and read the schedule.
template <eff::Effect... Effects>
using CtxOf = eff::Ctx<eff::Bg, eff::Row<Effects...>>;
using WaitCtx = CtxOf<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>;

struct CheckBrand final {};
using Item = std::uint64_t;
using Shape = ParkedMergeOf<Item, LaneCells{64}, LaneCount{8}>;
using CheckChannel = Shape::channel<CheckBrand>;
using Producer = CheckChannel::ProducerEnd;
using Consumer = CheckChannel::ConsumerEnd;
using BoxItem = ::foundation::core::Box<Item>;
using BoxChannel = ParkedMergeOf<BoxItem, LaneCells{64}, LaneCount{8}>::channel<CheckBrand>;
using BoxProducer = BoxChannel::ProducerEnd;
using BoxConsumer = BoxChannel::ConsumerEnd;

// The channel has the facts of the merge channel inside, but a push of a full lane waits for room.
template <class Channel>
[[nodiscard]] consteval bool waits_with_the_facts_inside() noexcept {
    ::foundation::alloc::PlaceFacts facts = Channel::inner_channel::place_facts();
    facts.when_full = ::foundation::alloc::FullAnswer::waits;
    return ::foundation::alloc::StatesPlaces<Channel> && Channel::place_facts() == facts;
}
static_assert(waits_with_the_facts_inside<CheckChannel>() && waits_with_the_facts_inside<BoxChannel>());
static_assert(CheckChannel::place_facts().places.raw() == 64 * 8);

// Each end is linear and owes a consume, the drop door does not end it, and a thread can own it.
// Only an end that the caller gives up closes.  The close notifies, so it takes a context that
// can wake a thread, and it gives its proof.
template <class End, class Ctx>
concept Closes = requires(End end, Ctx const& ctx) {
    { static_cast<End>(end).close(ctx) } -> std::same_as<::foundation::EndProof<std::remove_cvref_t<End>>>;
};
template <class End>
concept ClosesWithNoContext = requires(End end) { static_cast<End&&>(end).close(); };
template <class End>
inline constexpr bool ends_only_at_its_close =
    ::foundation::linear::is_linear_v<End> && ::foundation::linear::owes_consume_at_end(^^End)
    && !::foundation::linear::DroppableLinear<End> && ::fixy::thread::ThreadRight<End> && !Closes<End&, WaitCtx>
    && Closes<End&&, WaitCtx> && !ClosesWithNoContext<End> && !std::is_copy_constructible_v<End>
    && !std::is_move_assignable_v<End>;
static_assert(ends_only_at_its_close<Producer> && ends_only_at_its_close<Consumer>);
static_assert(ends_only_at_its_close<BoxProducer> && ends_only_at_its_close<BoxConsumer>);

// Each end holds the end of the inner channel and its channel.  A producer also holds its channel a
// second time for a notify, and the place of its room, and the consumer the count of the items.
static_assert(sizeof(Producer) == 56 && sizeof(Consumer) == 24);
static_assert(sizeof(BoxProducer) == sizeof(Producer) && sizeof(BoxConsumer) == sizeof(Consumer));

// A stage takes each end, as a pole whose doors take a context, and it reads the item of the end.
// A pipeline reads that the two poles share one channel.
static_assert(is_ctx_producer_handle_v<Producer> && is_ctx_consumer_handle_v<Consumer>);
static_assert(is_ctx_producer_handle_v<BoxProducer> && is_ctx_consumer_handle_v<BoxConsumer>);
static_assert(std::same_as<stage_output_handle_value_t<Producer>, Item>
              && std::same_as<stage_input_handle_value_t<Consumer>, Item>);
static_assert(std::same_as<stage_output_handle_value_t<BoxProducer>, BoxItem>
              && std::same_as<stage_input_handle_value_t<BoxConsumer>, BoxItem>);
static_assert(HandlesShareChannel<Producer, Consumer> && HandlesAgreeOnCapacity<Producer, Consumer>);

// Only the scope mint builds a channel.  Two threads can write it, because each door of it that
// writes takes the key of an end.
static_assert(!std::is_default_constructible_v<CheckChannel> && !std::is_move_constructible_v<CheckChannel>);
static_assert(::foundation::transfer::Synchronized<CheckChannel> && ::foundation::transfer::Synchronized<BoxChannel>);

// The context of each door that reads the schedule or parks.  The test of the channel tells which
// door takes which context.
static_assert(CtxReceivesParked<WaitCtx> && !CtxReceivesParked<CtxOf<eff::Effect::Bg, eff::Effect::Block>>);

// A refusal of a send gives the Box back, and a wait with no deadline has no full lane.
static_assert(std::same_as<Producer::Waited, ::foundation::core::OneOf<ItemTaken, ConsumerGone>>);
using GoneWithBox = GivenBack<ConsumerGone, BoxItem>;
static_assert(std::same_as<BoxProducer::Waited, ::foundation::core::OneOf<ItemTaken, GoneWithBox>>);
static_assert(::foundation::linear::is_linear_v<BoxProducer::Tried>);

}  // namespace fixy::concurrent::detail::parked_merge_checks
