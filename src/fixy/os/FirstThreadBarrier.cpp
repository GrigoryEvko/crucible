// The registration of the barrier of the process before the first thread of the base
// (the barrier of fixy/os/MemoryHelper.h).
//
// The thread door calls it in each program.  A program can link fixy with no memory helper (the property
// CRUCIBLE_HAS_NO_MEMORY_HELPER of CMakeLists.txt), and src/fixy/os/MemoryHelper.cpp holds the start step of the helper.
// So this body stands in a file of its own, and it reads only the state of the helper.

#include <fixy/os/MemoryHelper.h>

#include <fixy/os/RawThread.h>
#include <foundation/os/ProcessBarrier.h>

namespace fixy::pages::detail {

// Other code can start a thread between the count of the threads and the registration.  Then the registration only sleeps
// as it does in each process with more threads.
void prepare_first_thread_() noexcept {
    if (::fixy::thread::detail::has_started_thread()) return;
    MemoryHelperCell const& cell = memory_helper_cell;
    bool const has_helper = cell.is_prepared.load_acquire() != 0;
    if (has_helper && is_memory_helper_wanted_() && cell.cores.load_acquire() != HelperCores::one)
        ::foundation::os::register_process_barrier_of_one_thread();
}

}  // namespace fixy::pages::detail
