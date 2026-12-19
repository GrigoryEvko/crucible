// The door of fixy/os/SpinBudget.h: the start-up hook that computes the rate
// of the counter of the process (the rate of the header).
//
// On aarch64 the hook reads CNTFRQ_EL0.  On x86_64 it reads CPUID through
// foundation/os/Cpuid.h, and it takes the rate of leaf 0x15 only on an Intel
// core whose hypervisor door (foundation/os/Hypervisor.h) gives the presence
// absent.  Each other core takes the calibration against CLOCK_MONOTONIC
// through the clock door of fixy/os/MonotonicClock.h.
//
// The calibration reads the clock with no tag of Nondet, because a start-up
// hook has no context.  The reading leaves the hook only as the rate, and the
// rate leaves the header only as the end of a spin, which takes the tag (the
// gate of the header).  The file includes no system header.

#include <fixy/os/SpinBudget.h>

#include <fixy/os/ClockSource.h>
#include <fixy/os/Time.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/Hypervisor.h>
#include <foundation/os/SpinHint.h>

#include <cstdint>

namespace fixy::time {

namespace detail {

// One read of CLOCK_MONOTONIC in nanoseconds for the calibration of the
// start-up hook, or the error of the read.
[[nodiscard]] static ::foundation::core::Result<std::uint64_t, ::foundation::os::Errno>
read_calibration_clock_nanos_() noexcept;

// The one source of the key of clock_gettime with no context.  GrantKey of
// fixy/os/GrantKey.h names this class as a friend, and the class makes only
// that key.  Its one friend is the read of the calibration above, and the
// class is in this file only, so no other code reaches the key.  No object of
// the class exists.
class CalibrationClockKey final : ::foundation::NoObject<CalibrationClockKey> {
    friend ::foundation::core::Result<std::uint64_t, ::foundation::os::Errno> read_calibration_clock_nanos_() noexcept;

    [[nodiscard]] static constexpr ClockReadKey make_() noexcept { return ClockReadKey{}; }
};

static ::foundation::core::Result<std::uint64_t, ::foundation::os::Errno> read_calibration_clock_nanos_() noexcept {
    return read_clock_nanos(CalibrationClockKey::make_(), clockid_for(ClockSource_v::Monotonic));
}

}  // namespace detail

namespace {

constexpr std::uint64_t kNanosecondsPerSecond = 1000000000U;

// The time between the two samples of a calibration.
constexpr std::uint64_t kCalibrationWindowNanos = 100000;

// The reads of one sample.  The sample keeps the narrowest bracket.
constexpr std::uint32_t kBracketsPerSample = 8;

// The record of the start-up hook.  One copy in each library is correct: the
// hook of a copy writes it one time, at the load of its library, and only the
// deadlines of that library read it.  Each read comes after the write,
// because the thread of the read starts after main starts, or it reaches the
// library through the dlopen that ran the write.  Before the hook, the rate
// is zero (the rate of the header).
constinit TickRate tick_rate_at_load{};

// One read of CLOCK_MONOTONIC: the span from the start of the clock, or no
// value for a read that failed.
[[nodiscard]] ::foundation::core::Option<SpanNanos> read_monotonic_span() noexcept {
    return detail::read_calibration_clock_nanos_().match(
        [](std::uint64_t nanoseconds) noexcept {
            return ::foundation::core::Option<SpanNanos>::some(SpanNanos{nanoseconds});
        },
        [](::foundation::os::Errno) noexcept { return ::foundation::core::Option<SpanNanos>{}; });
}

// One read of CLOCK_MONOTONIC with the counter at the middle of the read.
struct ClockSample {
    SpanNanos since_clock_start{0};
    CounterTicks ticks{0};
};

// The sample of the narrowest of kBracketsPerSample brackets, or no value
// when no read is good.  A bracket is the counter before and after one read
// of the clock.  A preemption or an interrupt in a read widens its bracket,
// and the narrowest bracket holds the least of such a delay.  A counter that
// goes back in a bracket gives no width, and the bracket counts as no read.
[[nodiscard]] ::foundation::core::Option<ClockSample> read_clock_sample() noexcept {
    ::foundation::core::Option<ClockSample> best{};
    CounterTicks best_width{~std::uint64_t{0}};
    for (std::uint32_t bracket = 0; bracket < kBracketsPerSample; ++bracket) {
        CounterTicks const before{::foundation::os::read_spin_counter()};
        ::foundation::core::Option<SpanNanos> const read = read_monotonic_span();
        CounterTicks const after{::foundation::os::read_spin_counter()};
        for (SpanNanos const since_clock_start : read) {
            for (CounterTicks const width : ::foundation::core::checked_sub(after, before)) {
                if (width.raw() < best_width.raw()) {
                    best_width = width;
                    best = ::foundation::core::Option<ClockSample>::some(ClockSample{
                        .since_clock_start = since_clock_start, .ticks = CounterTicks{before.raw() + width.raw() / 2}});
                }
            }
        }
    }
    return best;
}

// Whether the clock read kCalibrationWindowNanos or more after the first
// sample, or failed.  A failed read and a read before the sample each end
// the wait, and the next sample then gives the answer.
[[nodiscard]] bool has_the_window_passed(ClockSample const& first) noexcept {
    return read_monotonic_span().match(
        [&first](SpanNanos now) noexcept {
            return ::foundation::core::checked_sub(now, first.since_clock_start)
                .match([](SpanNanos waited) noexcept { return waited.raw() >= kCalibrationWindowNanos; },
                       []() noexcept { return true; });
        },
        []() noexcept { return true; });
}

// The rate from two samples kCalibrationWindowNanos apart, or the rate of
// zero when the clock gives no good sample.  The two spans come from checked
// differences, so a sample that does not come after the first gives the rate
// of zero and no wrap.
[[nodiscard]] TickRate calibrate_against_the_clock() noexcept {
    CRUCIBLE_LET_ELSE(first, read_clock_sample(), TickRate{});
    while (!has_the_window_passed(first)) {
        CRUCIBLE_SPIN_PAUSE;
    }
    CRUCIBLE_LET_ELSE(last, read_clock_sample(), TickRate{});
    CRUCIBLE_LET_ELSE(span, ::foundation::core::checked_sub(last.since_clock_start, first.since_clock_start),
                      TickRate{});
    CRUCIBLE_LET_ELSE(ticks, ::foundation::core::checked_sub(last.ticks, first.ticks), TickRate{});
    if (span.raw() == 0 || ticks.raw() == 0) return TickRate{};
    return tick_rate_of(ticks, span);
}

#if defined(__x86_64__)

// The rate of leaf 0x15 of an Intel core with no hypervisor: the crystal
// clock in ECX times the ratio EBX / EAX.  The rate of zero when the core
// gives no such rate.  A presence other than absent counts as a guest.
[[nodiscard]] TickRate read_rate_of_leaf_15() noexcept {
    constexpr std::uint32_t kLeafOfTheCounter = 0x15;
    // "GenuineIntel" in the words EBX, EDX and ECX of leaf 0.
    constexpr std::uint32_t kIntelEbx = 0x756E6547U;
    constexpr std::uint32_t kIntelEdx = 0x49656E69U;
    constexpr std::uint32_t kIntelEcx = 0x6C65746EU;
    ::foundation::os::CpuidWords const vendor = ::foundation::os::read_cpuid(0, 0);
    bool const is_intel = vendor.ebx == kIntelEbx && vendor.edx == kIntelEdx && vendor.ecx == kIntelEcx;
    bool const is_guest = ::foundation::os::read_hypervisor_presence() != ::foundation::os::HypervisorPresence::absent;
    if (!is_intel || is_guest || vendor.eax < kLeafOfTheCounter) return TickRate{};
    ::foundation::os::CpuidWords const counter = ::foundation::os::read_cpuid(kLeafOfTheCounter, 0);
    if (counter.eax == 0 || counter.ebx == 0 || counter.ecx == 0) return TickRate{};
    return tick_rate_of(CounterTicks{std::uint64_t{counter.ecx} * counter.ebx},
                        SpanNanos{std::uint64_t{counter.eax} * kNanosecondsPerSecond});
}

#endif

// The rate of the counter of the core (the rate of the header).
[[nodiscard]] TickRate read_rate_of_counter() noexcept {
#if defined(__aarch64__)
    std::uint64_t hertz = 0;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(hertz));
    if (hertz != 0) return tick_rate_of(CounterTicks{hertz}, SpanNanos{kNanosecondsPerSecond});
#elif defined(__x86_64__)
    TickRate const of_leaf = read_rate_of_leaf_15();
    if (of_leaf.multiplier != 0) return of_leaf;
#endif
    return calibrate_against_the_clock();
}

// The hook of the rate.  The priority 104 comes after the start-up check of
// the kernel floor (101), and before each constructor with no priority.
[[gnu::constructor(104)]] void compute_tick_rate_at_start() noexcept { tick_rate_at_load = read_rate_of_counter(); }

}  // namespace

namespace detail {

TickRate read_tick_rate_() noexcept { return tick_rate_at_load; }

// The budget comes from the rate at each read, so it needs no cell of its
// own: a few products, on the path of a wait that spins.
::foundation::os::WaitBudget read_wait_budget_() noexcept {
    return wait_budget_of(::foundation::os::WaitFacts{}, tick_rate_at_load);
}

}  // namespace detail

}  // namespace fixy::time
