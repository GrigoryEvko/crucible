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

// The CPU word of an event that follows its process on each CPU, the two words
// of an event of each task on one CPU, and the group word of an event that leads
// no group and joins none.  The kernel refuses an event of each task on each
// CPU.
constexpr int kEachCpu = -1;
constexpr int kEachTask = -1;
constexpr int kFirstCpu = 0;
constexpr int kNoGroup = -1;

using OpenKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::perf_event_open>;

// Opens the event of attributes for task on cpu, each a word of perf_event_open.
core::Result<int, os::Errno> open_on(OpenKey key, EventAttributes const& attributes, int task, int cpu) noexcept {
    auto const call = ::fixy::granted_call(key);
    return os::result_of_restarted([call, &attributes, task, cpu] {
               return os::raw_syscall(call, static_cast<void const*>(&attributes), task, cpu, kNoGroup, kCloseOnExec);
           })
        .map([](std::uint64_t descriptor) noexcept { return static_cast<int>(descriptor); });
}

}  // namespace

core::Result<int, os::Errno> open_event_(OpenKey key, EventAttributes const& attributes, std::uint32_t task) noexcept {
    return open_on(key, attributes, core::bit_cast<int>(task), kEachCpu);
}

core::Result<int, os::Errno> open_event_of_each_task_(OpenKey key, EventAttributes const& attributes) noexcept {
    return open_on(key, attributes, kEachTask, kFirstCpu);
}

core::Result<std::uint64_t, os::Errno> read_count_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::read> key,
                                                   os::OpenNumber number) noexcept {
    using Count = core::Result<std::uint64_t, os::Errno>;
    int const descriptor = number.raw();
    std::uint64_t count = 0;
    // The kernel writes the whole word or gives an error, so a shorter read
    // is no count.
    auto const call = ::fixy::granted_call(key);
    return os::result_of_restarted([call, descriptor, &count] {
               return os::raw_syscall(call, descriptor, static_cast<void const*>(&count), sizeof(count));
           })
        .and_then([&count](std::uint64_t bytes) noexcept -> Count {
            if (bytes != sizeof(count)) return core::err(os::Errno::eio);
            return count;
        });
}

}  // namespace fixy::perf::detail
