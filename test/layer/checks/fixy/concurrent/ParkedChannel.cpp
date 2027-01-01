// The compile-time checks of fixy/concurrent/ParkedChannel.h.

#include <fixy/concurrent/ParkedChannel.h>

#include <fixy/concurrent/PermissionedBoxChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/Brand.h>
#include <foundation/alloc/Demand.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>
#include <utility>

namespace fixy::concurrent {

namespace detail::parked_channel_checks {

// Each end of a parked channel keeps a Ref of its channel, and the Ref names the
// brand of the channel (stated_brand_t of foundation/core/Ref.h).  A channel can
// have the scope brand of a call.  No door gives the token of a channel on such a
// brand, so no test can run its ends.  The two functions below open the ends.
// Their result types are deduced, so the check makes the compiler build their
// bodies for a scope brand.
struct WireTag {};

template <class Brand>
using ParkedOn = ParkedChannel<
    channel_t<int, 4, ::foundation::permissions::Permission<channel_tag::Whole<ChannelForm::wire, WireTag>, Brand>>>;

template <class Brand>
using ProducerToken = ::foundation::permissions::Permission<typename ParkedOn<Brand>::producer_tag, Brand>;
template <class Brand>
using ConsumerToken = ::foundation::permissions::Permission<typename ParkedOn<Brand>::consumer_tag, Brand>;

template <class Brand>
[[nodiscard]] auto open_producer(ParkedOn<Brand>& channel, ProducerToken<Brand>&& token) noexcept {
    return with_producer(channel, std::move(token),
                         [](auto producer) noexcept { return std::move(producer).release(); });
}

template <class Brand>
[[nodiscard]] auto open_consumer(ParkedOn<Brand>& channel, ConsumerToken<Brand>&& token) noexcept {
    return with_consumer(channel, std::move(token),
                         [](auto consumer) noexcept { return std::move(consumer).release(); });
}

consteval bool opens_both_ends_on_a_scope_brand() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Channel = ParkedOn<Scope>;
    using ProducerBack = decltype(open_producer<Scope>(std::declval<Channel&>(), std::declval<ProducerToken<Scope>>()));
    using ConsumerBack = decltype(open_consumer<Scope>(std::declval<Channel&>(), std::declval<ConsumerToken<Scope>>()));
    return std::is_same_v<ProducerBack, ProducerToken<Scope>> && std::is_same_v<ConsumerBack, ConsumerToken<Scope>>;
}
static_assert(opens_both_ends_on_a_scope_brand());

// A parked channel has the facts of the channel inside, but its push waits for room.  A
// channel of Box objects has the facts of the channel of its cells.
using Boxes = box_channel_t<
    int, 4,
    ::foundation::permissions::Permission<channel_tag::Whole<ChannelForm::wire, channel_witness::WitnessTag>,
                                          channel_witness::WitnessBrand>>;
template <class Channel>
[[nodiscard]] consteval bool waits_with_the_facts_of_(::foundation::alloc::PlaceFacts inside) noexcept {
    ::foundation::alloc::PlaceFacts const facts = Channel::place_facts();
    return ::foundation::alloc::StatesPlaces<Channel> && facts.when_full == ::foundation::alloc::FullAnswer::waits
        && facts.places == inside.places && facts.starters == inside.starters && facts.enders == inside.enders
        && facts.order == inside.order && facts.held_by_ender == inside.held_by_ender;
}
static_assert(Boxes::place_facts().when_full == ::foundation::alloc::FullAnswer::refuses);
static_assert(::foundation::alloc::StatesPlaces<Boxes> && Boxes::place_facts().places.raw() == 4);
static_assert(waits_with_the_facts_of_<ParkedChannel<Boxes>>(Boxes::place_facts()));
// The channel holds its Boxes as words in cells, and the fold counts each of them one time.
static_assert(::foundation::alloc::most_memory_of<ParkedChannel<Boxes>>().heap.raw()
              == 4 * ::foundation::alloc::most_memory_of<::foundation::core::Box<int>>().heap.raw());
// A receive gives the Box out of the channel, so the bound adds the Box in the hand of each side.
struct BoxHand final {
    ::foundation::core::Option<::foundation::core::Box<int>> held;
};
static_assert(::foundation::alloc::bound_part<ParkedChannel<Boxes>, BoxHand, BoxHand>().contents.raw() == 4 + 2);
static_assert(::foundation::alloc::bound_part<ParkedChannel<Boxes>, BoxHand, BoxHand>().memory.heap.raw()
              == 6 * ::foundation::alloc::most_memory_of<::foundation::core::Box<int>>().heap.raw());

}  // namespace detail::parked_channel_checks

}  // namespace fixy::concurrent
