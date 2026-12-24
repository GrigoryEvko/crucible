// The ring of a wire that carries a stream takes each kind of item through each of its doors
// (ring_item_walk.h).  At this capacity the kinds take both layouts
// (fixy/concurrent/WireRing.h).

#include <fixy/concurrent/WireRing.h>

#include "ring_item_walk.h"

#include <cstddef>

namespace {

namespace cc = ::fixy::concurrent;

// The least capacity at which a stream of each size with a measure takes the ring over lines.
constexpr std::size_t kWireCells = 256;

template <class Item>
using WireDoors = fixy_test::SideDoors<cc::WireRing<Item, kWireCells, fixy_test::ItemsOwner, cc::WireTraffic::stream>>;

template <class Kind>
constexpr bool takes_lines = cc::takes_stream_ring<typename Kind::Item, kWireCells>;
static_assert(takes_lines<foundation_test::NumberItem> && takes_lines<foundation_test::SmallMembersItem>
              && takes_lines<foundation_test::NamedPaddingItem>);
// An Option of a number and a class with one have 16 and 24 bytes, and only their tag keeps
// them from the lines.
static_assert(!takes_lines<foundation_test::OptionItem> && !takes_lines<foundation_test::HoldsOptionItem>
              && !takes_lines<foundation_test::HoldsOneOfItem> && !takes_lines<foundation_test::HoldsResultItem>);
static_assert(sizeof(foundation_test::OptionItem::Item) == 16 && sizeof(foundation_test::HoldsOptionItem::Item) == 24);

}  // namespace

int main() {
    // Eight turns of the walk are more than two laps of the cells.
    fixy_test::test_a_ring<WireDoors, 8>();
    return 0;
}
