// The perf event door of fixy (fixy/os/PerfEvent.h): the open of one event of
// the perf events of the kernel, and the read of a count.  It issues the raw
// primitive of foundation/os/Syscall.h, so this file includes no system
// header.  The test of the door compares the record of the attributes and
// the words of the header with <linux/perf_event.h>.  A call that a signal
// interrupts runs again.

#include <fixy/os/PerfEvent.h>

#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Syscall.h>

#include <cstdint>
#include <utility>

namespace fixy::perf::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The CPU word of an event that follows its process on each CPU, and the
// group word of an event that leads no group and joins none.
constexpr int kEachCpu = -1;
constexpr int kNoGroup = -1;

}  // namespace

core::Result<int, os::Errno> open_event_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::perf_event_open> key,
                                         EventAttributes const& attributes, std::uint32_t task) noexcept {
    constexpr os::Syscall call = ::fixy::granted_call(key);
    return os::result_of_restarted([&attributes, task] {
               return os::raw_syscall(call, static_cast<void const*>(&attributes), task, kEachCpu, kNoGroup,
                                      kCloseOnExec);
           })
        .map([](std::uint64_t descriptor) noexcept { return static_cast<int>(descriptor); });
}

core::Result<std::uint64_t, os::Errno> read_count_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::read> key,
                                                   os::OpenNumber number) noexcept {
    using Count = core::Result<std::uint64_t, os::Errno>;
    int const descriptor = number.raw();
    std::uint64_t count = 0;
    // The kernel writes the whole word or gives an error, so a shorter read
    // is no count.
    constexpr os::Syscall call = ::fixy::granted_call(key);
    return os::result_of_restarted([descriptor, &count] {
               return os::raw_syscall(call, descriptor, static_cast<void const*>(&count), sizeof(count));
           })
        .and_then([&count](std::uint64_t bytes) noexcept -> Count {
            if (bytes != sizeof(count)) return core::err(os::Errno::eio);
            return count;
        });
}

}  // namespace fixy::perf::detail
