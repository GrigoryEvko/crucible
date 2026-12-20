// The clock door of the base (fixy/os/MonotonicClock.h).  It is the one
// includer of <time.h>, and it reads only the constants of the clocks there.
//
// A read goes through the clock_gettime of the vDSO (foundation/os/Vdso.h),
// which reads the clocks in user space with no system call.  The vDSO gives
// each read that it cannot do to the system call, and it gives the word of
// the kernel, so a failed read carries the error of the kernel.  When the
// process has no vDSO clock, the door asks the kernel through the raw system
// call primitive, with the key of its caller.
//
// A sleep goes through clock_nanosleep raw (the owner decision of
// 2026-11-14), because the call has no path of the vDSO.  In a build with
// ThreadSanitizer, the primitive marks the sleep as a blocking call
// (the sanitizers of foundation/os/Syscall.h).

#include <fixy/os/MonotonicClock.h>

#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/os/Syscall.h>
#include <foundation/os/Vdso.h>

#include <time.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::time::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

using Reading = core::Result<os::KernelTimespec, os::Errno>;
using Slept = core::Result<core::Unit, os::Errno>;

// The ids of fixy/os/MonotonicClock.h are the clock ids of <time.h>.
static_assert(std::is_same_v<::clockid_t, std::underlying_type_t<ClockId>>,
              "the type of a ClockId is the clockid_t of <time.h>");
static_assert(std::to_underlying(ClockId::realtime) == CLOCK_REALTIME);
static_assert(std::to_underlying(ClockId::monotonic) == CLOCK_MONOTONIC);
static_assert(std::to_underlying(ClockId::process_cpu) == CLOCK_PROCESS_CPUTIME_ID);
static_assert(std::to_underlying(ClockId::thread_cpu) == CLOCK_THREAD_CPUTIME_ID);
static_assert(std::to_underlying(ClockId::monotonic_raw) == CLOCK_MONOTONIC_RAW);
static_assert(std::to_underlying(ClockId::boot) == CLOCK_BOOTTIME);

constexpr std::int64_t kNanosecondsPerSecond = 1000000000;
constexpr long kInterrupted = -static_cast<long>(os::Errno::eintr);

// The read of a clock through the system call, in a process with no vDSO
// clock.  It gives the error of the kernel, or the reading.
[[nodiscard]] CRUCIBLE_COLD Reading ask_the_kernel(ClockReadKey key, ClockId clock) noexcept {
    os::KernelTimespec reading{};
    long const word = os::raw_syscall(::fixy::granted_call(key), std::to_underlying(clock),
                                      os::Word{static_cast<void const*>(&reading)});
    return os::result_of(word).map([&reading](std::uint64_t) noexcept { return reading; });
}

// The time of CLOCK_MONOTONIC NANOS after the reading NOW.  The kernel
// refuses a nanosecond field outside of one second with EINVAL, and a sum
// past 64 bits has no deadline.
[[nodiscard]] Reading deadline_after(os::KernelTimespec const& now, std::uint64_t nanos) noexcept {
    if (now.nanoseconds < 0 || now.nanoseconds >= kNanosecondsPerSecond) {
        return core::err(os::Errno::einval);
    }
    auto const per_second = static_cast<std::uint64_t>(kNanosecondsPerSecond);
    auto const now_nanos = static_cast<std::uint64_t>(now.nanoseconds);
    CRUCIBLE_TRY(total, core::checked_add(now_nanos, nanos).ok_or(os::Errno::eoverflow));
    auto const carried_seconds = static_cast<std::int64_t>(total / per_second);
    CRUCIBLE_TRY(seconds, core::checked_add(now.seconds, carried_seconds).ok_or(os::Errno::eoverflow));
    return os::KernelTimespec{.seconds = seconds, .nanoseconds = static_cast<std::int64_t>(total % per_second)};
}

// Sleeps to DEADLINE on CLOCK_MONOTONIC.  A signal handler that runs during
// the sleep ends the call with EINTR, and the sleep then continues to the
// same deadline.  So the loop ends only at the deadline or at another error.
[[nodiscard]] Slept sleep_until(ClockSleepKey key, os::KernelTimespec const& deadline) noexcept {
    for (;;) {
        long const word = os::raw_syscall(::fixy::granted_call(key), CLOCK_MONOTONIC, TIMER_ABSTIME,
                                          os::Word{static_cast<void const*>(&deadline)}, os::Word{});
        if (word != kInterrupted) {
            return os::unit_of(word);
        }
    }
}

}  // namespace

Reading read_clock_(ClockReadKey key, ClockId clock) noexcept {
    return os::read_vdso_clock(std::to_underlying(clock))
        .match([](Reading reading) noexcept { return reading; },
               [key, clock]() noexcept { return ask_the_kernel(key, clock); });
}

Slept sleep_monotonic_(ClockWaitKeys keys, std::uint64_t nanos) noexcept {
    CRUCIBLE_TRY(now, read_clock_(keys.read, ClockId::monotonic));
    CRUCIBLE_TRY(deadline, deadline_after(now, nanos));
    return sleep_until(keys.sleep, deadline);
}

}  // namespace fixy::time::detail
