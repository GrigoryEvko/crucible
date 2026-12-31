#pragma once

// The perf event door of fixy: the open of one event of the perf events of
// the kernel (perf_event_open), and the read of the count of an event.
//
// mint_tracepoint_event opens the event of a tracepoint, which takes a BPF
// program and has no count to read.
//
// mint_perf_event opens one event of one task, on each CPU that runs the task.
// A Task can include the children that the task starts after the open, and the
// count then sums them.  An event with a period takes a sample at each period
// events, and a consumer, such as a BPF program that the kernel runs at each
// sample, reads its descriptor.  An event with no period is a counter, and
// read_timed_count gives its count.  The event starts enabled, so the door sends
// no ioctl.  The descriptor does not survive execve (PERF_FLAG_FD_CLOEXEC).
//
// Space of an event
//   An event states the space whose events it counts (EventSpace).  Most events
//   count user space alone, which needs no privilege where perf_event_paranoid
//   is 2 or less.  Two kinds of event count nothing that way:
//     - The kernel raises a CPU migration from its own code.  With the kernel
//       excluded, the open succeeds and the count stays zero.
//     - The driver of a dynamic PMU can refuse each filter of the space, as the
//       IBS driver of AMD does up to Linux 6.12, and then the open fails.
//   Such an event has the space user_and_kernel.  It needs CAP_PERFMON where
//   perf_event_paranoid is 2 or more, and the open gives the error of the kernel
//   without it.  The door never opens a smaller space in its place.
//
// Times of a count
//   A processor has few counters.  When more events ask for one, the kernel
//   gives it to them in turns, and an event with no counter counts nothing.
//   Its count is then too small, and the count alone does not tell it.
//   So read_timed_count gives a TimedCount, which shows no count by itself.
//   whole() gives the count only when the event had a counter from its open to
//   the read.  partial() gives the count with the time that the event was
//   enabled and the time that it had a counter.  The kernel knows only its own
//   turns: the host of a virtual machine can take the events of some time away
//   with no sign.
//
// Torn read
//   The kernel reads the count, then the enabled time, then the running time
//   (__perf_event_read_value of kernel/events/core.c).  Its lock keeps no thread
//   of the event from a switch between them.  A switch between the two times gives
//   a running time of a later moment, which is larger than the enabled time.  A
//   wait makes the running time smaller, so the two never look alike.
//   read_timed_count reads again after a torn read, so no TimedCount of it has more
//   running time than enabled time.  It reads at most kMostCountReads times, and
//   then it gives the error eagain.  A torn read needs a switch in the few
//   instructions between the two times.  On a crowded host, one of about 50 million
//   reads was torn.  So a second torn read in a row is rare already, and the bound
//   only keeps the call from a loop with no end.
//
// The door file src/fixy/os/PerfEvent.cpp issues the calls with the raw
// primitive of foundation/os/Syscall.h, so this header includes no system
// header.  detail::EventAttributes holds the first published layout of the
// struct perf_event_attr of the kernel, and the test of the door compares
// its bytes with the struct of <linux/perf_event.h>.  perf_event_open is a
// feature call of foundation/os/KernelFloor.h: a kernel with no perf events
// gives the error enosys to the caller.

#include <fixy/Qtt.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/Fd.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Process.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Lift.h>
#include <foundation/os/Errno.h>

#include <cstdint>
#include <utility>

namespace fixy::perf {

namespace eff = ::foundation::effects;

// The type word of struct perf_event_attr.  The kernel gives the type of a
// dynamic PMU, such as an IBS unit of AMD, in sysfs, so the type is a number
// and not a closed enumeration.
struct PmuTypeTag final {};
using PmuType = ::foundation::core::Id<PmuTypeTag, std::uint32_t>;

// The config word of struct perf_event_attr: the event of its PMU type.
struct EventConfigTag final {};
using EventConfig = ::foundation::core::Id<EventConfigTag, std::uint64_t>;

// The count of events between two samples of an event, or zero for a counter
// that takes no sample.
using SamplePeriod = ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint64_t>;

// The space whose events an event counts (the space of an event).
enum class EventSpace : std::uint32_t {
    user = 0,
    user_and_kernel = 1,
};

// An event: the type word and the config word of struct perf_event_attr, and the
// space that it counts.
struct Event final {
    PmuType type{0};
    EventConfig config{0};
    EventSpace space = EventSpace::user;
};

// The children that an event follows beside its task.  included is the
// inherit bit of the kernel.  Each thread or process that the task starts
// after the open gets a copy of the event, and so does each child of such a
// child.  The count of the event is then the sum of the copies, of the live
// children and of the ended children.  A child that the task started before
// the open gets no copy.
enum class Children : std::uint32_t {
    excluded = 0,
    included = 1,
};

// The number of a tracepoint in the running kernel, which the file
// events/CATEGORY/NAME/id of tracefs holds.
struct TracepointTag final {};
using TracepointId = ::foundation::core::Id<TracepointTag, std::uint32_t>;

// The task that an event follows: one thread, and its later children when
// children is included.  The kernel reads the id of a process as the id of
// its first thread, so the event of a ProcessId follows the first thread and
// not the other threads of the process.
class Task final {
    std::uint32_t id_ = 0;
    Children children_ = Children::excluded;

public:
    constexpr Task(::fixy::process::ProcessId process, Children children = Children::excluded) noexcept
        : id_{std::to_underlying(process)}, children_{children} {}
    constexpr Task(::fixy::process::ThreadId thread, Children children = Children::excluded) noexcept
        : id_{std::to_underlying(thread)}, children_{children} {}

    [[nodiscard]] constexpr std::uint32_t id() const noexcept { return id_; }
    [[nodiscard]] constexpr Children children() const noexcept { return children_; }
};

// The hardware events of the door: configs of the type PERF_TYPE_HARDWARE.
enum class HardwareEvent : std::uint64_t {
    instructions = 1,
    branch_misses = 5,
};

// The software events of the door: configs of the type PERF_TYPE_SOFTWARE.
enum class SoftwareEvent : std::uint64_t {
    cpu_migrations = 4,
    major_page_faults = 6,
    alignment_faults = 7,
};

// The caches of a cache event: cache ids of the type PERF_TYPE_HW_CACHE.
enum class Cache : std::uint8_t {
    last_level = 2,
    data_tlb = 3,
};

namespace detail {

// The words of <linux/perf_event.h> that the door uses.  The test of the
// door compares each word with the word of the kernel header.
inline constexpr std::uint32_t kTypeHardware = 0;  // PERF_TYPE_HARDWARE
inline constexpr std::uint32_t kTypeSoftware = 1;  // PERF_TYPE_SOFTWARE
inline constexpr std::uint32_t kTypeTracepoint = 2;  // PERF_TYPE_TRACEPOINT
inline constexpr std::uint32_t kTypeHardwareCache = 3;  // PERF_TYPE_HW_CACHE
inline constexpr std::uint32_t kTypeRaw = 4;  // PERF_TYPE_RAW
inline constexpr std::uint64_t kCacheOperationRead = 0;  // PERF_COUNT_HW_CACHE_OP_READ
inline constexpr std::uint64_t kCacheResultMiss = 1;  // PERF_COUNT_HW_CACHE_RESULT_MISS
inline constexpr std::uint32_t kAttributesSize = 64;  // PERF_ATTR_SIZE_VER0
inline constexpr std::uint64_t kInherit = std::uint64_t{1} << 1;  // the bit-field inherit
inline constexpr std::uint64_t kExcludeKernel = std::uint64_t{1} << 5;  // the bit-field exclude_kernel
inline constexpr std::uint64_t kExcludeHypervisor = std::uint64_t{1} << 6;  // the bit-field exclude_hv
inline constexpr std::uint64_t kCloseOnExec = std::uint64_t{1} << 3;  // PERF_FLAG_FD_CLOEXEC
// PERF_FORMAT_TOTAL_TIME_ENABLED and PERF_FORMAT_TOTAL_TIME_RUNNING.
inline constexpr std::uint64_t kReadTimes = 3;

// The first published layout of struct perf_event_attr (PERF_ATTR_SIZE_VER0).
// The kernel reads the size word, and it takes each field after these 64
// bytes as zero.  flags holds the bit-fields of the kernel struct from
// disabled up, and the platform is little-endian, so the first bit-field is
// bit 0.
struct EventAttributes final {
    std::uint32_t type = 0;
    std::uint32_t size = kAttributesSize;
    std::uint64_t config = 0;
    std::uint64_t sample_period = 0;
    std::uint64_t sample_type = 0;
    std::uint64_t read_format = 0;
    std::uint64_t flags = 0;
    std::uint32_t wakeup_events = 0;
    std::uint32_t breakpoint_type = 0;
    std::uint64_t config1 = 0;
};

// The attributes of event, with one sample each period events, or no sample for a
// period of zero.  The event starts enabled.  An event of user space excludes the
// kernel and the hypervisor, and an event of both spaces has no filter at all,
// because a driver can refuse each one.  An event whose children are included has
// the inherit bit.  A read gives the count and its two times.
[[nodiscard]] constexpr EventAttributes sample_attributes(Event event, SamplePeriod period,
                                                          Children children) noexcept {
    std::uint64_t const inherit = children == Children::included ? kInherit : 0;
    std::uint64_t const excluded = event.space == EventSpace::user ? kExcludeKernel | kExcludeHypervisor : 0;
    return EventAttributes{
        .type = event.type.raw(),
        .config = event.config.raw(),
        .sample_period = period.raw(),
        .read_format = kReadTimes,
        .flags = excluded | inherit,
    };
}

}  // namespace detail

// A time of an event on the clock of the kernel.
using EventTime = ::foundation::core::Quantity<::foundation::core::unit::Nanosecond, std::uint64_t>;

// A count that can miss the events of some time: the time that the event was enabled,
// and the time that it had a counter.  A reader that shows count shows the two times
// beside it.
struct PartialCount final {
    std::uint64_t count = 0;
    EventTime enabled{0};
    EventTime running{0};
};

// The count of an event at one read (the times of a count).  It shows its count only
// through whole() or partial(), so each reader says which of the two it needs.
class TimedCount final {
    PartialCount read_{};

public:
    constexpr explicit TimedCount(PartialCount read) noexcept : read_{read} {}

    // The count, or no value when the event waited for a counter for some of its time.
    [[nodiscard]] constexpr ::foundation::core::Option<std::uint64_t> whole() const noexcept {
        if (read_.enabled != read_.running) return ::foundation::core::none;
        return ::foundation::core::some(read_.count);
    }

    [[nodiscard]] constexpr PartialCount partial() const noexcept { return read_; }
};

// The most reads of one count (the torn read).
inline constexpr std::uint32_t kMostCountReads = 8;

namespace detail {

// The attributes of the event of tracepoint, with no sample.
[[nodiscard]] constexpr EventAttributes tracepoint_attributes(TracepointId tracepoint) noexcept {
    return EventAttributes{.type = kTypeTracepoint, .config = tracepoint.raw()};
}

// Opens the event of attributes for each task on the CPU 0, with no group and
// with PERF_FLAG_FD_CLOEXEC, and gives the descriptor.  A call of the door file.
// PerfEventDoor is the one caller that keeps the descriptor.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
open_event_of_each_task_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::perf_event_open> key,
                         EventAttributes const& attributes) noexcept;

// Opens the event of attributes for the task with the id task on each CPU,
// with no group and with PERF_FLAG_FD_CLOEXEC, and gives the descriptor.  A
// call of the door file.  PerfEventDoor is the one caller that keeps the
// descriptor.  The key names the call (fixy/os/GrantKey.h).
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
open_event_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::perf_event_open> key, EventAttributes const& attributes,
            std::uint32_t task) noexcept;

// The count of the event of descriptor and its times: the three words of a read
// with the format kReadTimes, or eagain when each of kMostCountReads reads was
// torn.  A call of the door file, with the key of its call.
[[nodiscard]] ::foundation::core::Result<TimedCount, ::foundation::os::Errno>
read_count_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::read> key,
            ::foundation::os::OpenNumber descriptor) noexcept;

}  // namespace detail

// A hardware event.
[[nodiscard]] constexpr Event hardware_event(HardwareEvent event) noexcept {
    return Event{.type = PmuType{detail::kTypeHardware}, .config = EventConfig{std::to_underlying(event)}};
}

// A software event.  The kernel raises a CPU migration from its own code, so that
// event counts both spaces.  It raises the two faults at the user code that took them.
[[nodiscard]] constexpr Event software_event(SoftwareEvent event) noexcept {
    return Event{.type = PmuType{detail::kTypeSoftware},
                 .config = EventConfig{std::to_underlying(event)},
                 .space = event == SoftwareEvent::cpu_migrations ? EventSpace::user_and_kernel : EventSpace::user};
}

// The event of config zero of a dynamic PMU, such as an IBS unit of AMD.  Its driver
// can refuse a filter of the space, so the event counts both spaces, and its consumer
// drops the samples of the kernel that it does not want.
[[nodiscard]] constexpr Event dynamic_event(PmuType type) noexcept {
    return Event{.type = type, .config = EventConfig{0}, .space = EventSpace::user_and_kernel};
}

// A read that misses cache.  The config packs the cache in its first byte,
// the operation in its second byte and the result in its third byte.
[[nodiscard]] constexpr Event cache_read_miss(Cache cache) noexcept {
    return Event{.type = PmuType{detail::kTypeHardwareCache},
                 .config = EventConfig{std::uint64_t{std::to_underlying(cache)} | (detail::kCacheOperationRead << 8U)
                                       | (detail::kCacheResultMiss << 16U)}};
}

// An event of the processor by its code in the manual of the vendor, for an
// event that the kernel does not name.  One code is a different event on a
// processor of another vendor, so the caller reads the vendor first.
[[nodiscard]] constexpr Event processor_event(EventConfig code) noexcept {
    return Event{.type = PmuType{detail::kTypeRaw}, .config = code};
}

// The row comes from the syscall atom, so the gate and the catalog in
// fixy/atoms/Syscall.h cannot disagree.  The catalog puts perf_event_open in
// the privilege family, which lifts to IO and Block.
using perf_event_row_t = eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::perf_event_open>>;

template <typename Ctx>
concept CtxFitsPerfEventMint = eff::IsCtx<Ctx> && eff::CtxAdmits<Ctx, perf_event_row_t>;

// The rights of an event: the read of its count, and the family of the
// ioctls of a perf event.
inline constexpr ::fixy::os::RightSet perf_event_rights = ::fixy::os::RightSet::read | ::fixy::os::RightSet::ioctl_perf;

// The handle of an event, and its borrow.
using PerfEventHandle = ::fixy::os::Handle<::fixy::os::kind::PerfEvent, perf_event_rights>;

template <::fixy::os::RightSet Rights>
using PerfEventRef = ::fixy::os::HandleRef<::fixy::os::kind::PerfEvent, Rights>;

// The rights and the handle of the event of a tracepoint.  Its count is the
// count of one CPU, which no reader wants, so the handle holds no read.
inline constexpr ::fixy::os::RightSet tracepoint_event_rights = ::fixy::os::RightSet::ioctl_perf;
using TracepointEventHandle = ::fixy::os::Handle<::fixy::os::kind::PerfEvent, tracepoint_event_rights>;

// Declared here and defined below PerfEventDoor, because PerfEventDoor names
// each as its friend, and a friend must already have been declared.
template <eff::IsCtx Ctx>
    requires CtxFitsPerfEventMint<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<PerfEventHandle>, ::foundation::os::Errno>
mint_perf_event(Ctx const&, Event event, SamplePeriod period, Task task) noexcept;

template <eff::IsCtx Ctx>
    requires CtxFitsPerfEventMint<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<TracepointEventHandle>, ::foundation::os::Errno>
mint_tracepoint_event(Ctx const&, TracepointId tracepoint) noexcept;

// The door to perf_event_open.  No object of it exists.  Its members are
// private, and its friends are the two mints.  A Handle befriends this class,
// so the handle of an event comes only from a mint, after its gate.
class PerfEventDoor final : ::foundation::NoObject<PerfEventDoor> {
    template <eff::IsCtx FriendCtx>
        requires CtxFitsPerfEventMint<FriendCtx>
    friend auto mint_perf_event(FriendCtx const&, Event, SamplePeriod, Task) noexcept
        -> ::foundation::core::Result<Linear<PerfEventHandle>, ::foundation::os::Errno>;

    template <eff::IsCtx FriendCtx>
        requires CtxFitsPerfEventMint<FriendCtx>
    friend auto mint_tracepoint_event(FriendCtx const&, TracepointId) noexcept
        -> ::foundation::core::Result<Linear<TracepointEventHandle>, ::foundation::os::Errno>;

    // Returns the error of the kernel on failure and no handle.
    [[nodiscard]] static ::foundation::core::Result<TracepointEventHandle, ::foundation::os::Errno>
    open_tracepoint_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::perf_event_open> key,
                     TracepointId tracepoint) noexcept {
        return ::fixy::fs::detail::OpenedDescriptorDoor::admit<::fixy::fs::OpenedType::of_call>(
            detail::open_event_of_each_task_(key, detail::tracepoint_attributes(tracepoint)),
            [](::fixy::fs::OpenedDescriptor<::fixy::fs::OpenedType::of_call> descriptor) noexcept {
                return TracepointEventHandle{std::move(descriptor)};
            });
    }

    // Returns the error of the kernel on failure and no handle.
    [[nodiscard]] static ::foundation::core::Result<PerfEventHandle, ::foundation::os::Errno>
    open_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::perf_event_open> key, Event event, SamplePeriod period,
          Task task) noexcept {
        return ::fixy::fs::detail::OpenedDescriptorDoor::admit<::fixy::fs::OpenedType::of_call>(
            detail::open_event_(key, detail::sample_attributes(event, period, task.children()), task.id()),
            [](::fixy::fs::OpenedDescriptor<::fixy::fs::OpenedType::of_call> descriptor) noexcept {
                return PerfEventHandle{std::move(descriptor)};
            });
    }
};

// Opens event for task, on each CPU that runs it, in the space of the event.  A
// period above zero takes one sample each period events, and a period of zero opens
// a counter that takes no sample.  The error of the kernel tells why an open
// failed: eacces or eperm for a host whose perf_event_paranoid or capabilities
// refuse the event or its space, enoent or eopnotsupp for an event that no PMU of
// the host has, esrch for no such task, and enosys for a kernel with no perf
// events.
template <eff::IsCtx Ctx>
    requires CtxFitsPerfEventMint<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<PerfEventHandle>, ::foundation::os::Errno>
mint_perf_event(Ctx const& ctx, Event event, SamplePeriod period, Task task) noexcept {
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::perf_event_open>(ctx);
    return PerfEventDoor::open_(key, event, period, task).map([](PerfEventHandle handle) noexcept {
        return mint_linear<PerfEventHandle>(std::move(handle));
    });
}

// Opens the event of tracepoint, to which a BPF program attaches
// (attach_bpf_program of fixy/os/Bpf.h).  The kernel runs the program at each
// event of the tracepoint, for each task and on each CPU, although the event
// names the CPU 0.  The error of the kernel tells why an open failed: einval for
// a number of no tracepoint, eacces or eperm for a process that cannot trace,
// and enodev for a host whose CPU 0 is offline.
template <eff::IsCtx Ctx>
    requires CtxFitsPerfEventMint<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<TracepointEventHandle>, ::foundation::os::Errno>
mint_tracepoint_event(Ctx const& ctx, TracepointId tracepoint) noexcept {
    auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::perf_event_open>(ctx);
    return PerfEventDoor::open_tracepoint_(key, tracepoint).map([](TracepointEventHandle handle) noexcept {
        return mint_linear<TracepointEventHandle>(std::move(handle));
    });
}

// The read of a count is a read of a descriptor, which the catalog puts in the
// file family, and that family lifts to IO and Block.  The read of a perf
// event never waits.
using perf_count_row_t = eff::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::read>>;

template <typename Ctx>
concept CtxFitsPerfCountRead = eff::IsCtx<Ctx> && eff::CtxAdmits<Ctx, perf_count_row_t>;

// The count of a counter that mint_perf_event opened with a period of zero (the times
// of a count): the events of its task in its space since the open.  The borrow of an
// empty handle gives ebadf.  A row of torn reads gives eagain (the torn read).
// Complexity: one system call, and one more for each torn read, at most
// kMostCountReads.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsPerfCountRead<Ctx> && ::fixy::os::HoldsRights<Rights, ::fixy::os::RightSet::read>
[[nodiscard]] inline ::foundation::core::Result<TimedCount, ::foundation::os::Errno>
read_timed_count(Ctx const& ctx, PerfEventRef<Rights> counter) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(counter));
    return detail::read_count_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::read>(ctx), descriptor);
}

}  // namespace fixy::perf
