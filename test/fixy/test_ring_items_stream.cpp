// The ring over lines of items takes each kind of item that a line holds through each of its
// doors (ring_item_walk.h), with the count in each line and with the count in its own line.

#include <fixy/concurrent/StreamRing.h>

#include <foundation/core/StreamLines.h>

#include "ring_item_walk.h"

namespace {

namespace cc = ::fixy::concurrent;
using ::foundation::core::CountPlace;

template <class Kind, CountPlace Where>
constexpr bool fits_a_line = ::foundation::core::StreamLineValue<typename Kind::Item, Where>;

// The walk leaves out only the kinds that no line holds: an item of more than one line, and
// each kind with the tag of a sum.
template <CountPlace Where>
constexpr bool takes_each_plain_kind =
    fits_a_line<foundation_test::NumberItem, Where> && fits_a_line<foundation_test::ByteItem, Where>
    && fits_a_line<foundation_test::SmallMembersItem, Where> && fits_a_line<foundation_test::NamedPaddingItem, Where>;
template <CountPlace Where>
constexpr bool takes_a_sum =
    fits_a_line<foundation_test::OptionItem, Where> || fits_a_line<foundation_test::HoldsOptionItem, Where>
    || fits_a_line<foundation_test::HoldsOneOfItem, Where> || fits_a_line<foundation_test::HoldsResultItem, Where>;
static_assert(takes_each_plain_kind<CountPlace::in_the_line> && takes_each_plain_kind<CountPlace::in_its_own_line>);
static_assert(!takes_a_sum<CountPlace::in_the_line> && !takes_a_sum<CountPlace::in_its_own_line>);

template <CountPlace Where>
void walk_each_kind_of_a_line() {
    foundation_test::for_each_ring_item([]<class Kind>() {
        if constexpr (fits_a_line<Kind, Where>) {
            using Ring = cc::StreamRing<typename Kind::Item, fixy_test::kRingCells, fixy_test::ItemsOwner, Where>;
            fixy_test::RingWalk<Kind, fixy_test::SideDoors<Ring>> walk{};
            walk.run();
        }
    });
}

}  // namespace

int main() {
    walk_each_kind_of_a_line<CountPlace::in_the_line>();
    walk_each_kind_of_a_line<CountPlace::in_its_own_line>();
    return 0;
}
