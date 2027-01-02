// The compile-time checks of fixy/concurrent/EventCount.h.

#include <fixy/concurrent/EventCount.h>

#include <foundation/Transfer.h>
#include <foundation/core/OwnerParts.h>

namespace fixy::concurrent::detail::event_count_checks {

// Each part of the count is a cell with one step for each thread, or const.  So each stage of a
// plan can notify one count (the cell of many writers of foundation/core/OwnerParts.h).
static_assert(::foundation::transfer::Synchronized<EventCount>);
static_assert(::foundation::core::detail::is_cell_of_many_writers_(^^EventCount));

}  // namespace fixy::concurrent::detail::event_count_checks
