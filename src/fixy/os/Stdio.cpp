// The door file of fixy/os/Stdio.h: the read of standard input.  It issues
// the raw read of foundation/os/Syscall.h on descriptor 0, so it includes no
// system header.

#include <fixy/os/Stdio.h>

#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace fixy::os::detail {

namespace {

namespace core = ::foundation::core;
namespace kernel = ::foundation::os;

// The descriptor of standard input.
constexpr int kStandardInput = 0;

}  // namespace

core::Result<std::size_t, kernel::Errno> read_standard_input_(char* first, std::size_t count) noexcept {
    return kernel::result_of_restarted(
               [first, count] { return kernel::raw_syscall(kernel::Syscall::read, kStandardInput, first, count); })
        .map([](std::uint64_t bytes) noexcept { return static_cast<std::size_t>(bytes); });
}

}  // namespace fixy::os::detail
