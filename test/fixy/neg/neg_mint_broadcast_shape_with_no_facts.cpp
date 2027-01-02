// Negative-compile test.  This file must fail to compile.
//
// The channel of a shape states no facts as a part that holds contents, so nobody could add up the most
// memory of the program (foundation/alloc/PlaceFacts.h).  The mint of the scope asks for the facts.
//
// Expected diagnostic: the deleted mint_broadcast says that the channel states no bound.

#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/Brand.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
using Base = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;

// A broadcast channel that hides the facts of the channel inside.
template <::foundation::brand::IsBrand Brand>
struct SilentChannel : Base::channel<Brand> {
    using Base::channel<Brand>::BroadcastChannel;
    static void place_facts() = delete("this channel states nothing");
};
struct Silent final {
    using item_type = Base::item_type;
    using consumer_count = Base::consumer_count;
    using consumers_of_mint = Base::consumers_of_mint;
    template <::foundation::brand::IsBrand Brand>
    using channel = SilentChannel<Brand>;
};

constexpr auto kBody = [](auto& /*channel*/, auto producer, auto consumers) noexcept {
    static_cast<void>(std::move(producer).close());
    static_cast<void>(consumers.take_last().expect("the list holds one consumer").close());
    std::move(consumers).expect_empty("the list held one consumer");
};

}  // namespace

int main() {
    // The same body opens the channel that states its facts, so only the facts refuse the second call.
    static_cast<void>(cc::mint_broadcast<Base>(::foundation::effects::testing::test().alloc,
                                               Base::consumer_count::constant<1>(), kBody));
    static_cast<void>(cc::mint_broadcast<Silent>(::foundation::effects::testing::test().alloc,
                                                 Silent::consumer_count::constant<1>(), kBody));
    return 0;
}
