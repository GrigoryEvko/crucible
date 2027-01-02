// The compile-time checks of crucible/MarkQueue.h.

#include <crucible/MarkQueue.h>

#include <foundation/alloc/PlaceFacts.h>

#include <cstddef>

namespace crucible::detail::mark_queue_checks {

using Marks = MarkQueue<8, 64>;

// The facts of the queue as a part that holds marks: the near slots and the slots behind them.  A full
// queue ends its oldest mark, and the count of the drops names that loss.
static_assert(::foundation::alloc::StatesPlaces<Marks>);
static_assert(Marks::place_facts().places.raw() == 8 + 64 && Marks::place_facts().held_by_ender.raw() == 8 + 64
              && Marks::place_facts().order == ::foundation::alloc::EndOrder::first_in_first_out
              && Marks::place_facts().when_full == ::foundation::alloc::FullAnswer::ends_oldest);

// The program writes the lines of the near slots and of its two counts, the stage writes one line with
// its two counts, and the slots of the queue follow.
static_assert(sizeof(Marks) == 8 * 32 + 64 + 64 + 64 * 16);

}  // namespace crucible::detail::mark_queue_checks
