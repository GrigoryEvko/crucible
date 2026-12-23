// The merge ring takes each kind of item through each of its doors (ring_item_walk.h).

#include <fixy/Core.h>
#include <fixy/concurrent/MergeRing.h>

#include "ring_item_walk.h"

#include <cstddef>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
using fixy_test::ItemsOwner;
using fixy_test::kNondet;

template <class Item>
struct MergeDoors final {
    using Ring = cc::MergeRing<Item, cc::LaneCells{fixy_test::kRingCells}, cc::LaneCount{1}, ItemsOwner>;
    using ConsumerProof = typename Ring::ConsumerProof;
    Ring ring{};
    typename Ring::LaneLease lease{ring.claim_lane(kNondet).expect("the ring has a free lane")};

    [[nodiscard]] bool push(Item const& item) noexcept { return lease.try_push(item); }
    [[nodiscard]] std::size_t push_batch(::fixy::View<Item const> items) noexcept {
        return lease.try_push_batch(items);
    }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept {
        return ring.try_pop(ItemsOwner::prove<ConsumerProof>(), kNondet);
    }
    template <std::size_t Count>
    [[nodiscard]] auto pop_batch() noexcept {
        return ::fixy::build_fixed_array<Item, Count>([&from = ring](auto run) noexcept -> std::size_t {
            return from.try_pop_batch(ItemsOwner::prove<ConsumerProof>(), kNondet, std::move(run));
        });
    }
    template <class Body>
    [[nodiscard]] std::size_t visit(Body&& body) noexcept {
        return ring.try_visit(ItemsOwner::prove<ConsumerProof>(), kNondet, std::forward<Body>(body));
    }
};

}  // namespace

int main() {
    fixy_test::test_a_ring<MergeDoors>();
    return 0;
}
