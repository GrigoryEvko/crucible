// A task names its place also after the call of the thread door, so the places must end after
// the tasks.  Here the places end first, and the tasks run again.  The body of the door stands
// in another unit, so only the mark of its parameter tells of the store.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Region.h>

namespace core = ::foundation::core;
namespace detail = ::fixy::thread::detail;

[[nodiscard]] static bool run_two_times(fixy::thread::ThreadOptions const& options, core::Alloc alloc) noexcept {
    detail::thread_task tasks[2]{};
    {
        fixy::thread::ThreadPlace places[2]{};
        static_cast<void>(detail::run_talking_thread_tasks(core::detail::view_of_array_(tasks),
                                                           core::detail::view_of_array_(places), options, alloc));
    }
    return detail::run_thread_tasks(core::detail::view_of_array_(tasks), options, alloc).is_ok();
}

int main() {
    return run_two_times(fixy::thread::ThreadOptions{}, ::foundation::effects::testing::test().alloc) ? 0 : 1;
}
