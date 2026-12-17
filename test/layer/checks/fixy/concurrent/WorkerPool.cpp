// The compile-time checks of fixy/concurrent/WorkerPool.h.

#include <fixy/concurrent/WorkerPool.h>

namespace fixy::concurrent {

namespace detail::worker_pool_self_test {

// An owner of a frame, which mints no proof.
struct FrameOwner final {};

using Frame = JobFrame<int, FrameOwner>;

// The job, the thief and the named pad fill the first cache line, and the
// latch fills the second, so the frame holds no padding byte.
static_assert(sizeof(Frame) == 128);
static_assert(alignof(Frame) == 64);

}  // namespace detail::worker_pool_self_test

}  // namespace fixy::concurrent
