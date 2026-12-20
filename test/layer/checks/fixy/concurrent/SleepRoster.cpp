// The compile-time checks of fixy/concurrent/SleepRoster.h.

#include <fixy/concurrent/SleepRoster.h>

namespace fixy::concurrent {

// A post into an empty queue wakes the jobs past the searchers, up to the
// sleepers.
static_assert(wakes_of_post(PostedJobs{1}, QueueBefore::empty, 0, 3) == 1);
static_assert(wakes_of_post(PostedJobs{1}, QueueBefore::empty, 1, 3) == 0);
static_assert(wakes_of_post(PostedJobs{4}, QueueBefore::empty, 1, 3) == 3);
static_assert(wakes_of_post(PostedJobs{4}, QueueBefore::empty, 2, 8) == 2);
static_assert(wakes_of_post(PostedJobs{1}, QueueBefore::empty, 0, 0) == 0);

// A post into a queue that held work wakes each job, up to the sleepers, also
// while workers search: the searchers did not take the work before it.
static_assert(wakes_of_post(PostedJobs{1}, QueueBefore::holding, 1, 3) == 1);
static_assert(wakes_of_post(PostedJobs{1}, QueueBefore::holding, 5, 3) == 1);
static_assert(wakes_of_post(PostedJobs{4}, QueueBefore::holding, 5, 3) == 3);
static_assert(wakes_of_post(PostedJobs{1}, QueueBefore::holding, 0, 0) == 0);

}  // namespace fixy::concurrent
