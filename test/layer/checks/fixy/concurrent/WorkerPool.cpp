// The compile-time checks of fixy/concurrent/WorkerPool.h.

#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/SpinLock.h>
#include <foundation/Locked.h>
#include <foundation/Transfer.h>

namespace fixy::concurrent {

namespace detail::worker_pool_self_test {

// An owner of a frame, which mints no proof.
struct FrameOwner final {};

using Frame = JobFrame<int, FrameOwner>;

// The job, the thief and the named pad fill the first cache line, and the
// latch fills the second, so the frame holds no padding byte.
static_assert(sizeof(Frame) == 128);
static_assert(alignof(Frame) == 64);

using Worker = PoolWorker<2, 1>;
struct TakesTheWorker final {
    Worker& worker;
};

// A joiner can sleep and can help with a job of another caller.  So no body under a lock and
// no kernel reaches a worker, also not behind a second class.  The gates of
// fixy/os/SpinLock.h refuse it with the contexts of its pool.
struct HoldsTheTaker final {
    TakesTheWorker& taker;
};
struct Section final {
    Worker& worker;
    void operator()(int& value) const noexcept { ++value; }
};
struct PlainSection final {
    void operator()(int& value) const noexcept { ++value; }
};
static_assert(!::foundation::transfer::ReachesNoParkingDoor<Worker&>);
static_assert(!::foundation::transfer::ReachesNoParkingDoor<TakesTheWorker>);
static_assert(!::foundation::transfer::ReachesNoParkingDoor<HoldsTheTaker>);
static_assert(::foundation::transfer::ReachesNoParkingDoor<PlainSection, int>);
static_assert(::foundation::LockBody<PlainSection, int> && !::foundation::LockBody<Section, int>);
static_assert(::fixy::spin::ReachesNoGateContext<PlainSection> && !::fixy::spin::ReachesNoGateContext<Section>);

}  // namespace detail::worker_pool_self_test

}  // namespace fixy::concurrent
