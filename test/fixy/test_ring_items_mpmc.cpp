// The MPMC ring takes each kind of item through each of its doors (ring_item_walk.h).

#include <fixy/Core.h>
#include <fixy/concurrent/MpmcRing.h>

#include "ring_item_walk.h"

#include <cstddef>
#include <utility>

namespace {

using fixy_test::kNondet;

template <class Item>
struct MpmcDoors final {
    ::fixy::concurrent::MpmcRing<Item, fixy_test::kRingCells> ring{};

    [[nodiscard]] bool push(Item const& item) noexcept { return ring.try_push(item); }
    [[nodiscard]] std::size_t push_batch(::fixy::View<Item const> items) noexcept { return ring.try_push_batch(items); }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept { return ring.try_pop(kNondet); }
    template <std::size_t Count>
    [[nodiscard]] auto pop_batch() noexcept {
        return ::fixy::build_fixed_array<Item, Count>(
            [&from = ring](auto run) noexcept -> std::size_t { return from.try_pop_batch(kNondet, std::move(run)); });
    }
};

}  // namespace

int main() {
    fixy_test::test_a_ring<MpmcDoors>();
    return 0;
}
