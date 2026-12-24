// The compile-time checks of fixy/concurrent/ParkedChannel.h.

#include <fixy/concurrent/ParkedChannel.h>

#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/Brand.h>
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

}  // namespace detail::parked_channel_checks

}  // namespace fixy::concurrent
