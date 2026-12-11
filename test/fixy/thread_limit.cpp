// The limit of the threads of the user of thread_limit.h.

#include "thread_limit.h"

#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[limit-threads-user]: a limit of the threads of the user makes the C library refuse a thread start")
#include <sys/resource.h>

namespace test_thread_limit {

// A limit of the address space would also refuse the maps of the sanitizer,
// so the limit is on the threads of the user.
bool limit_threads_to_one() noexcept {
    ::rlimit limit{};
    if (::getrlimit(RLIMIT_NPROC, &limit) != 0) return false;
    limit.rlim_cur = 1;
    return ::setrlimit(RLIMIT_NPROC, &limit) == 0;
}

}  // namespace test_thread_limit
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
