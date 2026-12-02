// A producer of a lanes channel holds a share of the pool of the producer
// root, and no Permission of the producer, so a parked producer of a lane has
// close and no release.  The same body with close compiles.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

struct LanesTag {};

int main() {
    namespace eff = ::foundation::effects;
    namespace cc = ::fixy::concurrent;
    auto root =
        ::foundation::permissions::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, LanesTag>>();
    using Parked = cc::ParkedChannel<cc::channel_t<std::uint64_t, 2, decltype(root), cc::LaneCount{2}>>;
    auto tokens =
        ::foundation::permissions::mint_permission_split<Parked::producer_tag, Parked::consumer_tag>(std::move(root));
    auto parts = cc::mint_lanes_channel<Parked>(std::move(tokens.at(::foundation::core::index<0>())));
    auto lanes = parts.take_lanes().expect("the first take gives the first set");
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    cc::with_producer(eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx),
                      std::move(lanes.at(::foundation::core::index<1>())),
                      [](auto producer) noexcept -> void { static_cast<void>(std::move(producer).release()); });
    return 0;
}
