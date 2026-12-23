// The ring of lanes takes each kind of item through each of its doors (ring_item_walk.h).

#include <fixy/Core.h>
#include <fixy/concurrent/LaneRing.h>

#include "ring_item_walk.h"

namespace {

namespace cc = ::fixy::concurrent;
using fixy_test::ItemsOwner;

template <class Item>
struct LaneDoors final {
    using Ring = cc::LaneRing<Item, fixy_test::kRingCells, cc::LaneCount{1}, ItemsOwner>;
    using ConsumerProof = typename Ring::ConsumerProof;
    Ring ring{};
    typename Ring::LaneProducer producer{ring.open_lane(ItemsOwner::first_lane<Ring>())};

    [[nodiscard]] bool push(Item const& item) noexcept { return ring.try_push(producer, item); }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept { return ring.try_pop(ItemsOwner::prove<ConsumerProof>()); }
};

}  // namespace

int main() {
    fixy_test::test_a_ring<LaneDoors>();
    return 0;
}
