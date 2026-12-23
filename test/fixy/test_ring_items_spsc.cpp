// The SPSC ring takes each kind of item through each of its doors (ring_item_walk.h).

#include <fixy/Core.h>
#include <fixy/concurrent/SpscRing.h>

#include "ring_item_walk.h"

#include <cstddef>
#include <utility>

namespace {

using fixy_test::ItemsOwner;

template <class Item>
struct SpscDoors final {
    using Ring = ::fixy::concurrent::SpscRing<Item, fixy_test::kRingCells, ItemsOwner>;
    using ProducerProof = typename Ring::producer_proof;
    using ConsumerProof = typename Ring::consumer_proof;
    Ring ring{};
    typename Ring::ProducerPosition producer{ring.open_producer(ItemsOwner::prove<ProducerProof>())};
    typename Ring::ConsumerPosition consumer{ring.open_consumer(ItemsOwner::prove<ConsumerProof>())};

    [[nodiscard]] bool push(Item const& item) noexcept {
        return ring.try_push_proven(ItemsOwner::prove<ProducerProof>(), producer, item);
    }
    [[nodiscard]] std::size_t push_batch(::fixy::View<Item const> items) noexcept {
        return ring.try_push_batch_proven(ItemsOwner::prove<ProducerProof>(), producer, items);
    }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept {
        return ring.try_pop_proven(ItemsOwner::prove<ConsumerProof>(), consumer);
    }
    template <std::size_t Count>
    [[nodiscard]] auto pop_batch() noexcept {
        return ::fixy::build_fixed_array<Item, Count>(
            [&from = ring, &own = consumer](auto run) noexcept -> std::size_t {
                return from.try_pop_batch_proven(ItemsOwner::prove<ConsumerProof>(), own, std::move(run));
            });
    }
    template <class Body>
    [[nodiscard]] std::size_t visit(Body&& body) noexcept {
        return ring.try_visit_proven(ItemsOwner::prove<ConsumerProof>(), consumer, std::forward<Body>(body));
    }
};

}  // namespace

int main() {
    fixy_test::test_a_ring<SpscDoors>();
    return 0;
}
