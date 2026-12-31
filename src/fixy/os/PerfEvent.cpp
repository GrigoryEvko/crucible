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

// The words of a read with the format kReadTimes, in the order of the kernel.
struct CountWords final {
    std::uint64_t count = 0;
    std::uint64_t enabled = 0;
    std::uint64_t running = 0;
};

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

core::Result<TimedCount, os::Errno> read_count_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::read> key,
                                                os::OpenNumber number) noexcept {
    int const descriptor = number.raw();
    auto const call = ::fixy::granted_call(key);
    for (std::uint32_t turn = 0; turn < kMostCountReads; ++turn) {
        CountWords words{};
        CRUCIBLE_TRY(bytes, os::result_of_restarted([call, descriptor, &words] {
                         return os::raw_syscall(call, descriptor, static_cast<void const*>(&words), sizeof(words));
                     }));
        // The kernel writes the three words or gives an error, so a shorter read
        // is no count.
        if (bytes != sizeof(words)) return core::err(os::Errno::eio);
        // More running time than enabled time is a torn read (the torn read).
        if (words.running <= words.enabled) [[likely]] {
            return TimedCount{PartialCount{
                .count = words.count, .enabled = EventTime{words.enabled}, .running = EventTime{words.running}}};
        }
    }
    return core::err(os::Errno::eagain);
}

}  // namespace fixy::perf::detail
