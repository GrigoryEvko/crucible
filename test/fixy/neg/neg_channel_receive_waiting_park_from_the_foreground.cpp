// A context of the hot path owns no Block, so the consumer handle of a channel
// refuses it each wait policy (the policy of fixy/concurrent/EventCount.h).  The
// foreground asks the handle for a wait, so it would sleep in the kernel on the
// hot path.

#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

struct WireTag {};

int main() {
    auto root = ::foundation::permissions::mint_permission_root<
        ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::wire, WireTag>>();
    using Wire = ::fixy::concurrent::channel_t<int, 8, decltype(root)>;
    Wire channel{};
    ::fixy::concurrent::EventCount events{};
    auto tokens =
        ::foundation::permissions::mint_permission_split<Wire::producer_tag, Wire::consumer_tag>(std::move(root));
    auto token = ::fixy::concurrent::with_consumer(
        channel, std::move(tokens.at(::foundation::core::index<1>())), [&events](auto consumer) noexcept {
            using ::fixy::concurrent::operator""_us;
            using ShortSpin = ::fixy::concurrent::SpinFor<1_us>;
            [[maybe_unused]] auto got =
                consumer.template receive_waiting<ShortSpin>(::foundation::effects::testing::foreground(), events);
            return std::move(consumer).release();
        });
    return 0;
}
