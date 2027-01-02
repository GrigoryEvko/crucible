// The compile-time checks of fixy/concurrent/WorkerPool.h.

#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/SpinLock.h>
#include <foundation/Locked.h>
#include <foundation/Transfer.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Region.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/Verbs.h>

namespace fixy::concurrent {

namespace detail::worker_pool_self_test {

// An owner of a frame, which mints no proof.
struct FrameOwner final {};

using Frame = JobFrame<int, FrameOwner>;

// The job, the thief and the named pad fill the first cache line, and the
// latch fills the second, so the frame holds no padding byte.
static_assert(sizeof(Frame) == 128);
static_assert(alignof(Frame) == 64);

// The closed surface of a worker.  Each door of the list that takes a body returns only
// after the last member ended the body, and index() takes nothing.  So no borrow of a body
// stays in the worker, and the mark keeps_own_borrows{} is right.
using Worker = PoolWorker<2, 1>;
inline constexpr ::foundation::core::TextView worker_names{
    "Pool PoolWorker operator= index join join_waiting_halves for_each_grain for_each_waiting_grain map_grains "
    "reduce_grains for_each_waiting_span"};
CRUCIBLE_CLOSED_SURFACE(worker_names, Worker);
static_assert(::foundation::core::detail::type_parts_v<Worker>.keeps_own_borrows);

// A map gives an object.  A body of a grain gives nothing, or a Result of Unit.
using Grain = ::foundation::core::GrainId;
static_assert(GrainMap<int (*)(Worker&, Grain) noexcept, Worker>);
static_assert(!GrainMap<int const& (*)(Worker&, Grain) noexcept, Worker>);
static_assert(!GrainMap<void (*)(Worker&, Grain) noexcept, Worker>);
static_assert(GrainBody<void (*)(Worker&, Grain) noexcept, Worker>);
static_assert(
    GrainBody<::foundation::core::Result<::foundation::core::Unit, Cancelled> (*)(Worker&, Grain) noexcept, Worker>);
static_assert(!GrainBody<::foundation::core::Result<int, Cancelled> (*)(Worker&, Grain) noexcept, Worker>);

// So a body of a frame door can take the worker, and a cell that can keep a borrow stays
// refused beside it.
struct TakesTheWorker final {
    Worker& worker;
};
struct TakesTheWorkerAndAView final {
    Worker& worker;
    ::foundation::core::View<int>& kept;
};
static_assert(::foundation::core::StoresNoBorrowOutside<TakesTheWorker>);
static_assert(!::foundation::core::StoresNoBorrowOutside<TakesTheWorkerAndAView>);

// A joiner can sleep and can help with a job of another caller.  So no body under a lock and
// no kernel reaches a worker, also not behind a second class.  The gates of
// fixy/os/SpinLock.h and the visits of a ring refuse it with the contexts of its pool.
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
static_assert(::foundation::effects::ReachesNoWaitContext<PlainSection>
              && !::foundation::effects::ReachesNoWaitContext<Section>);

}  // namespace detail::worker_pool_self_test

}  // namespace fixy::concurrent
