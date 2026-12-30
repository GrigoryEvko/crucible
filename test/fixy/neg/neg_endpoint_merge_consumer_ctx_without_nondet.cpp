// An endpoint of the consumer of a merge channel pops a merge, so the context of
// the endpoint holds Nondet.  The foreground context holds no atom, and the mint
// of the endpoint refuses it.  The endpoint would otherwise give its pop the tag of
// a context that cannot hold it.  The consumer lives in the scope of its channel,
// so the mint stands in the body of mint_merge.

#include <fixy/Core.h>
#include <fixy/channels/Endpoint.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/concurrent/MergeChannel.h>

#include <foundation/effects/Ctx.h>

#include <utility>

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;

namespace {

using Shape = c::MergeOf<int, c::LaneCells{8}, c::LaneCount{2}>;
using FgCtx = eff::Ctx<eff::ctx_cap::Fg, eff::Row<>>;

}  // namespace

int main() {
    const FgCtx ctx = eff::testing::foreground();
    auto body = [&ctx](auto&, auto consumer, auto producers) noexcept {
        using Channel = typename decltype(consumer)::channel_type;
        auto endpoint =
            fixy::channels::mint_endpoint<Channel, fixy::channels::Direction::Consumer>(ctx, std::move(consumer));
        static_cast<void>(endpoint);
        static_cast<void>(producers.take_last().expect("the list holds a producer").close());
        std::move(producers).expect_empty("the list held one producer");
    };
    static_cast<void>(c::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<1>(), body));
    return 0;
}
