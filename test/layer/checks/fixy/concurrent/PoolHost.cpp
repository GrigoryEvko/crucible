// The compile-time checks of fixy/concurrent/PoolHost.h.

#include <fixy/concurrent/PoolHost.h>

#include <foundation/core/EndOrder.h>

namespace fixy::concurrent {

// The thread of each seat serves the pool of the host, so the seats stand after the
// pool, and they join before the pool ends.
static_assert(::foundation::core::check_end_order<PoolHost<4, 1>>());

}  // namespace fixy::concurrent
