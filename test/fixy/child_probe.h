#pragma once

// What a test asks the kernel about a child beside the child door of
// fixy/os/Process.h: the dumpable flag of the process, and the numbers of the system
// calls at which a traced child stops.

#include <fixy/os/Process.h>
#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[reads-dumpable-flag]: the test reads the dumpable flag and the system call numbers of the child")
#include <sys/prctl.h>
#include <sys/syscall.h>

namespace child_probe {

// The dumpable flag of the calling process (PR_GET_DUMPABLE): 0 when the
// kernel writes no core dump of it, or 1 when it does.
[[nodiscard]] inline int dumpable_flag_of_this_process() noexcept { return ::prctl(PR_GET_DUMPABLE, 0, 0, 0, 0); }

// The numbers of the system calls that a traced child makes.
inline constexpr ::fixy::process::SyscallNumber kGetpidNumber{SYS_getpid};
inline constexpr ::fixy::process::SyscallNumber kOpenatNumber{SYS_openat};
// read_file opens with openat2 on a kernel with OPENAT2_REGULAR, and with
// openat on an older kernel.  The path is the second argument of each.
inline constexpr ::fixy::process::SyscallNumber kOpenat2Number{SYS_openat2};
inline constexpr ::fixy::process::SyscallNumber kWriteNumber{SYS_write};
inline constexpr ::fixy::process::SyscallNumber kRenameatNumber{SYS_renameat};
inline constexpr ::fixy::process::SyscallNumber kLinkatNumber{SYS_linkat};
inline constexpr ::fixy::process::SyscallNumber kUnlinkatNumber{SYS_unlinkat};

}  // namespace child_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
