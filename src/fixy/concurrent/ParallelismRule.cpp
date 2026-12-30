// The doors of the parallelism rule that a loop, a spawn and a pipeline of the
// base call one time each (the count door of fixy/concurrent/ParallelismRule.h).

#include <fixy/concurrent/ParallelismRule.h>

#include <cstddef>

namespace fixy::concurrent {

std::size_t ParallelismRule::count_threads(PartShape shape, WorkBudget budget, std::size_t parts) noexcept {
    return count_threads_for(read_host_facts_(), shape, budget, parts);
}

CallShape ParallelismRule::shape_loop(WorkBudget budget, std::size_t parts) noexcept {
    return shape_loop_for(read_host_facts_(), budget, parts);
}

CallShape ParallelismRule::shape_loop_or_stated(::foundation::core::Option<CallShape> stated, WorkBudget budget,
                                                std::size_t parts) noexcept {
    return stated.match([parts](CallShape shape) noexcept { return shape.with_at_most(parts); },
                        [budget, parts]() noexcept { return shape_loop(budget, parts); });
}

MemberOrder ParallelismRule::order_starts(WorkBudget budget) noexcept {
    return order_starts_for(read_host_facts_(), budget);
}

}  // namespace fixy::concurrent
