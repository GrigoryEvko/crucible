// The door of fixy/os/SpinBudget.h: the start-up hook that computes the rate
// of the counter of the process (the rate of the header), and the one
// definition of WaitFactsDoor, the door of the writes of the facts of the
// process of foundation/os/WaitBudget.h.
//
// The hook also times the pause of the plain arm, and reads the steal share
// of /proc/stat through the read with no tag of foundation/os/File.h, because
// a start-up hook has no context.  The facts leave the object of the process
// only as a budget of the wait engine, or with the tag of Nondet.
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
#include <fixy/os/HostReads.h>
#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Text.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/File.h>
#include <foundation/os/Hypervisor.h>
#include <foundation/os/PathText.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

// The door of the writes of the facts of the process (facts of the process
// of foundation/os/WaitBudget.h).  This file holds its one definition, so
// only the code of this file writes the object of the process: the start-up
// hook, fix_wake_cost_ and claim_wake_probe_.  No object of the class
// exists.
class foundation::os::WaitFactsDoor final : ::foundation::NoObject<WaitFactsDoor> {
public:
    // The rate of the process: the rate that it holds, or else the rate of
    // calibrate, which the first writer fixes (RateCell::settle).
    template <class Calibrate>
        requires std::is_nothrow_invocable_r_v<TickRate, Calibrate&>
    [[nodiscard]] static TickRate settle_rate(Calibrate&& calibrate) noexcept {
        return detail::process_wait_facts.rate_.settle(calibrate);
    }

    // Writes the pause, or the steal share, when the process holds none.
    // True when the write took.
    [[nodiscard]] static bool fix_pause(WaitNanoseconds pause) noexcept {
        return detail::process_wait_facts.fix_pause_(pause);
    }
    [[nodiscard]] static bool fix_steal(StealShare steal) noexcept {
        return detail::process_wait_facts.fix_steal_(steal);
    }

    // Writes the wake cost from source, when no source of the same or a
    // higher rank wrote first.  True when the write took.
    [[nodiscard]] static bool fix_wake(WakeSource source, WaitNanoseconds wake) noexcept {
        return detail::process_wait_facts.fix_wake_(source, wake);
    }

    // True for the one caller that may probe the wake cost.
    [[nodiscard]] static bool claim_wake_probe() noexcept { return detail::process_wait_facts.claim_wake_probe_(); }
};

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
[[nodiscard]] ::foundation::os::TickRate calibrate_against_the_clock() noexcept {
    using ::foundation::os::TickRate;
    CRUCIBLE_LET_ELSE(first, read_clock_sample(), TickRate{});
    while (!has_the_window_passed(first)) {
        CRUCIBLE_SPIN_PAUSE;
    }
    CRUCIBLE_LET_ELSE(last, read_clock_sample(), TickRate{});
    CRUCIBLE_LET_ELSE(span, ::foundation::core::checked_sub(last.since_clock_start, first.since_clock_start),
                      TickRate{});
    CRUCIBLE_LET_ELSE(ticks, ::foundation::core::checked_sub(last.ticks, first.ticks), TickRate{});
    if (span.raw() == 0 || ticks.raw() == 0) return TickRate{};
    return ::foundation::os::tick_rate_of(ticks, span);
}

#if defined(__x86_64__)

// The rate of leaf 0x15 of an Intel core with no hypervisor: the crystal
// clock in ECX times the ratio EBX / EAX.  The rate of zero when the core
// gives no such rate.  A presence other than absent counts as a guest.
[[nodiscard]] ::foundation::os::TickRate read_rate_of_leaf_15() noexcept {
    using ::foundation::os::TickRate;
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
    return ::foundation::os::tick_rate_of(CounterTicks{std::uint64_t{counter.ecx} * counter.ebx},
                                          SpanNanos{std::uint64_t{counter.eax} * kNanosecondsPerSecond});
}

#endif

// The rate of the counter of the core (the rate of the header).
[[nodiscard]] ::foundation::os::TickRate read_rate_of_counter() noexcept {
#if defined(__aarch64__)
    std::uint64_t hertz = 0;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(hertz));
    if (hertz != 0) return ::foundation::os::tick_rate_of(CounterTicks{hertz}, SpanNanos{kNanosecondsPerSecond});
#elif defined(__x86_64__)
    ::foundation::os::TickRate const of_leaf = read_rate_of_leaf_15();
    if (of_leaf.multiplier != 0) return of_leaf;
#endif
    return calibrate_against_the_clock();
}

// The pause of the plain arm of the process: the time of kPauseProbeTurns
// turns over the turns, or none at the rate of zero or for a counter that
// did not rise (the wait facts of the process of the header).
[[nodiscard]] ::foundation::core::Option<::foundation::os::WaitNanoseconds>
measure_pause(::foundation::os::TickRate rate) noexcept {
    using Time = ::foundation::core::Option<::foundation::os::WaitNanoseconds>;
    ::foundation::os::SpinArm const arm = ::foundation::os::spin_choice_of_process().plain;
    std::uint64_t const before = ::foundation::os::read_spin_counter();
    for (std::uint32_t turn = 0; turn < kPauseProbeTurns; ++turn) {
        ::foundation::os::spin_turn(arm);
    }
    std::uint64_t const after = ::foundation::os::read_spin_counter();
    if (after <= before) return Time{};
    return ::foundation::os::nanoseconds_of(rate, CounterTicks{after - before})
        .match(
            [](::foundation::os::WaitNanoseconds total) noexcept {
                return Time::some(::foundation::os::WaitNanoseconds{total.raw() / kPauseProbeTurns});
            },
            []() noexcept { return Time{}; });
}

// The bytes of the read of /proc/stat: more than its first line.
inline constexpr std::size_t kStatTextBytes = 256;

// The first line of a text, with no newline.  Complexity: linear in the line.
[[nodiscard]] ::foundation::core::TextView first_line_of(::foundation::core::TextView text) noexcept {
    std::size_t length = 0;
    for (char const character : text) {
        if (character == '\n') break;
        ++length;
    }
    return text.prefix_up_to(length);
}

// The steal share of the process, from the first line of /proc/stat, the
// line of each CPU together, or none when the read fails or the line does
// not parse.  The hook reads the file through the read with no tag, and the
// line goes through the one parse of /proc/stat of fixy/os/HostReads.h.
[[nodiscard]] ::foundation::core::Option<::foundation::os::StealShare> read_steal_share() noexcept {
    using Share = ::foundation::core::Option<::foundation::os::StealShare>;
    ::foundation::core::FixedText<kStatTextBytes> text{};
    if (::foundation::os::detail::read_file_floor_(::foundation::os::AbsoluteCText{"/proc/stat"}, text).is_err()) {
        return Share{};
    }
    return ::fixy::os::cpu_times_of_line(first_line_of(text.view()))
        .match(
            [](::fixy::os::CpuTimes times) noexcept {
                return times.owner == ::fixy::os::CpuTimesOwner::all_cpus ? ::fixy::os::steal_share_of(times) : Share{};
            },
            []() noexcept { return Share{}; });
}

}  // namespace

namespace detail {

// The hook of the rate and of the wait facts of the process, at the start
// step wait_facts of foundation/StartOrder.h.  It comes after the start-up
// check of the kernel floor and after the choice of the spin arms
// (src/foundation/os/SpinHint.cpp), whose plain arm the pause times, and
// before each constructor with no priority.
// The hook of a later library finds the rate and the facts of the first one,
// and it measures nothing again.  The hooks of two libraries that run at the
// same time can both measure, and each keeps the value of the first write.
//
// A wait reads the facts through foundation/os/WaitBudget.h, which names no
// symbol of this file.  So each link of fixy names the hook (the option
// --require-defined of fixy in CMakeLists.txt), and the linker takes this
// file from libfixy.a into each program and each shared library that links
// fixy.  A rename of the hook fails each such link.  No header declares the
// hook, so no other code calls it.  The attribute stands on this first
// declaration: GCC drops the priority of an attribute on a later declaration
// of the function, which then runs among the constructors with no priority.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::wait_facts))]] void
settle_wait_facts_at_start_() noexcept;

void settle_wait_facts_at_start_() noexcept {
    using Door = ::foundation::os::WaitFactsDoor;
    ::foundation::os::TickRate const rate = Door::settle_rate([]() noexcept { return read_rate_of_counter(); });
    ::foundation::os::WaitFacts const facts = ::foundation::os::detail::process_wait_facts.read_facts();
    if (facts.pause.is_none()) {
        for (::foundation::os::WaitNanoseconds const pause : measure_pause(rate)) {
            static_cast<void>(Door::fix_pause(pause));
        }
    }
    if (facts.steal.is_none()) {
        for (::foundation::os::StealShare const steal : read_steal_share()) {
            static_cast<void>(Door::fix_steal(steal));
        }
    }
}

bool fix_wake_cost_(::foundation::os::WakeSource source, ::foundation::os::WaitNanoseconds wake) noexcept {
    return ::foundation::os::WaitFactsDoor::fix_wake(source, wake);
}

bool claim_wake_probe_() noexcept { return ::foundation::os::WaitFactsDoor::claim_wake_probe(); }

}  // namespace detail

}  // namespace fixy::time
