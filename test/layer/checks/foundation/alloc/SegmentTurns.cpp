// The compile-time checks of foundation/alloc/SegmentTurns.h.

#include <foundation/alloc/SegmentTurns.h>

namespace foundation::alloc::segment_turns_checks {

// The type of the turns bounds the live ones, and two segments more are free.
static_assert(SegmentTurns<3>::kMostLive == 1 && SegmentTurns<10>::kMostLive == 8);

// Each set stands on lines of its own, and the count of the live turns with the
// table, which a write or a read of a row reads, stands on a third line.  A field
// beside the turns in their owner shares no line with a set.
static_assert(alignof(SegmentTurns<10>) == 64 && sizeof(SegmentTurns<10>) == 3 * 64);
static_assert(alignof(SegmentTurns<512>) == 64 && sizeof(SegmentTurns<512>) == 3 * 64);

}  // namespace foundation::alloc::segment_turns_checks
