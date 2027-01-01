// The door file of the name of a thread (fixy/os/ThreadTasks.h).  It issues prctl with the raw
// primitive of foundation/os/Syscall.h.  The thread door and the memory helper both name a
// thread.  Each program links the memory helper, and most programs start no thread, so this
// file is a member of its own and brings no other part of the thread door into the link.

#include <fixy/os/ThreadTasks.h>

#include <fixy/os/GrantKey.h>
#include <foundation/os/PrctlWords.h>
#include <foundation/os/Syscall.h>

namespace fixy::thread::detail {

// prctl(PR_SET_NAME) names the calling thread, as pthread_setname_np of the
// C library does for its own thread.  The kernel copies at most 15
// characters and a zero, and ThreadName holds at most that.  In a build with
// a sanitizer, the primitive gives the call to the interceptor of prctl, so
// the reports of the sanitizer name the thread (the sanitizers of
// foundation/os/Syscall.h).
void name_calling_thread_sys(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::prctl> key,
                             ThreadName const& name) noexcept {
    static_cast<void>(::foundation::os::raw_syscall(::fixy::granted_call(key), ::foundation::os::kPrctlSetName,
                                                    static_cast<void const*>(name.c_str())));
}

}  // namespace fixy::thread::detail
