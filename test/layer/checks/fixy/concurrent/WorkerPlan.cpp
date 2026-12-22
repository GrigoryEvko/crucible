// The compile-time checks of fixy/concurrent/WorkerPlan.h.

#include <fixy/concurrent/WorkerPlan.h>

namespace fixy::concurrent {

namespace detail::worker_plan_self_test {

using FirstWorkers = ::foundation::core::FixedArray<std::uint32_t, 8>;

// The first workers of the first eight caller slots of a pool of workers.
[[nodiscard]] consteval FirstWorkers first_workers_of(WorkerCount workers) noexcept {
    FirstWorkers first{};
    for (std::uint32_t slot = 0; slot < 8; ++slot) {
        first.set(::foundation::core::Index<8>::mask(slot), first_worker_of_slot(CallerSlotId{slot}, workers).raw());
    }
    return first;
}

// Eight slots on eight workers start at eight different workers, and the
// slots of the first 2 and 4 callers start as far apart as they can.
static_assert(first_workers_of(WorkerCount{8}) == FirstWorkers{0u, 4u, 2u, 6u, 1u, 5u, 3u, 7u});

// A count of workers that is no power of two: each start is a worker of the
// pool, and the first four callers start at four different workers.
static_assert(first_workers_of(WorkerCount{6}) == FirstWorkers{0u, 3u, 1u, 4u, 0u, 3u, 2u, 5u});
static_assert(first_workers_of(WorkerCount{1}) == FirstWorkers{0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u});

// The last slot and the most workers stay inside the pool.
static_assert(first_worker_of_slot(CallerSlotId{1023}, WorkerCount{1022}).raw() == 1021);

}  // namespace detail::worker_plan_self_test

}  // namespace fixy::concurrent
