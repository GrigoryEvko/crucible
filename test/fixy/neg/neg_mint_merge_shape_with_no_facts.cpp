// Negative-compile test.  This file must fail to compile.
//
// The channel of a shape states no facts as a part that holds contents, so nobody could add up the most
// memory of the program (foundation/alloc/PlaceFacts.h).  The mint of the scope asks for the facts.
//
// Expected diagnostic: the deleted mint_merge says that the channel states no bound.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/Brand.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
using Base = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;

// A merge channel that hides the facts of the channel inside.
template <::foundation::brand::IsBrand Brand>
struct SilentChannel : Base::channel<Brand> {
    using Base::channel<Brand>::MergeChannel;
    static void place_facts() = delete("this channel states nothing");
};
struct Silent final {
    using item_type = Base::item_type;
    using producer_count = Base::producer_count;
    using lanes_of_mint = Base::lanes_of_mint;
    template <::foundation::brand::IsBrand Brand>
    using channel = SilentChannel<Brand>;
};

constexpr auto kBody = [](auto& /*channel*/, auto consumer, auto producers) noexcept {
    static_cast<void>(std::move(consumer).close());
    static_cast<void>(producers.take_last().expect("the list holds one producer").close());
    std::move(producers).expect_empty("the list held one producer");
};

}  // namespace

int main() {
    // The same body opens the channel that states its facts, so only the facts refuse the second call.
    static_cast<void>(
        cc::mint_merge<Base>(::foundation::effects::testing::test().alloc, Base::producer_count::constant<1>(), kBody));
    static_cast<void>(cc::mint_merge<Silent>(::foundation::effects::testing::test().alloc,
                                             Silent::producer_count::constant<1>(), kBody));
    return 0;
}
