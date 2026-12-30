// The door file of the usage of the process (fixy/os/ProcessUsage.h).  It issues getrusage
// with the raw primitive of foundation/os/Syscall.h.

#include <fixy/os/ProcessUsage.h>

#include <fixy/os/GrantKey.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>

namespace fixy::process {

namespace os = ::foundation::os;

::foundation::core::Result<PageFaults, os::Errno> read_page_faults(PageFaultsKey key) noexcept {
    os::KernelUsage usage{};
    CRUCIBLE_TRY(read, os::unit_of(os::raw_syscall(::fixy::granted_call(key), os::kUsageOfProcess,
                                                   static_cast<void const*>(&usage))));
    static_cast<void>(read);
    return PageFaults{.minor = usage.minor_faults, .major = usage.major_faults};
}

}  // namespace fixy::process
