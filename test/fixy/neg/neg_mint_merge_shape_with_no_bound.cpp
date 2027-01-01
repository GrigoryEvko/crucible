// Negative-compile test.  This file must fail to compile.
//
// The channel of a shape states its facts, but it has no largest count of contents.  A part with no
// bound would make each sum of the memory of a program too small (foundation/alloc/PlaceFacts.h).
//
// Expected diagnostic: the deleted mint_merge says that the channel states no bound.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/Brand.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
using Base = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{2}>;

// A merge channel whose facts name no count of places.
template <::foundation::brand::IsBrand Brand>
struct EndlessChannel : Base::channel<Brand> {
    using Base::channel<Brand>::MergeChannel;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{.when_full = ::foundation::alloc::FullAnswer::waits};
    }
};
struct Endless final {
    using item_type = Base::item_type;
    using producer_count = Base::producer_count;
    using lanes_of_mint = Base::lanes_of_mint;
    template <::foundation::brand::IsBrand Brand>
    using channel = EndlessChannel<Brand>;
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
    static_cast<void>(cc::mint_merge<Endless>(::foundation::effects::testing::test().alloc,
                                              Endless::producer_count::constant<1>(), kBody));
    return 0;
}
