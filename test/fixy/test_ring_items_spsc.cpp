// The SPSC ring takes each kind of item through each of its doors (ring_item_walk.h).

#include <fixy/concurrent/SpscRing.h>

#include "ring_item_walk.h"

namespace {

template <class Item>
using SpscDoors =
    fixy_test::SideDoors<::fixy::concurrent::SpscRing<Item, fixy_test::kRingCells, fixy_test::ItemsOwner>>;

}  // namespace

int main() {
    fixy_test::test_a_ring<SpscDoors>();
    return 0;
}
