#pragma once

// The readers of the facts of a host that its kernel gives in sysfs and
// procfs.  A caller reads each fact one time at start, or at a cold point
// that it states.
//
// Facts of the start, with the tags IO and Block
//   read_timekeeping_facts(io, block)
//                  the clocksource of the kernel, and the clocksources that
//                  it offers
//   read_idle_facts(io, block)
//                  the cpuidle driver and its governor
//   read_idle_states(alloc, io, block, cpu)
//                  the idle states of one CPU, each with its name, its exit
//                  latency, its target residency and its switch
//   read_l3_group(io, block, cpu)
//                  the CPUs that share the L3 cache of one CPU
//
// Counters, with the tags IO, Block and Nondet, because a sample changes
// from read to read
//   read_cpu_steal(alloc, io, block, nondet)
//                  the steal of each CPU from /proc/stat, in the ticks of
//                  procfs
//   read_local_timer_counts(alloc, io, block, nondet)
//                  the count of the local timer of each CPU from
//                  /proc/interrupts: the line LOC on x86_64 and the line
//                  arch_timer on aarch64.  The result names the line.  The
//                  kernel makes the file at the read, which takes about
//                  1.8 ms on a guest of 240 CPUs, so a caller reads it at
//                  start or at a cold point only
//   read_thread_schedstat(io, block, nondet)
//   read_task_schedstat(io, block, nondet, thread)
//                  the run time, the run delay and the timeslices of the
//                  calling thread or of a thread of the process
//   read_process_threads(io, block, nondet)
//                  the count of the threads of the process, and if its first
//                  thread ended
//
// Unknowns
//   A name that no enumerator names gives none, never a guess, and a list of
//   names counts each unknown name.  A file that the kernel does not give
//   (enoent), such as the cpuidle directory of a kernel with no cpuidle,
//   gives none or an empty value.  Each other error of the kernel gives a
//   HostReadError with its step.  A file that does not hold the grammar of
//   its kind gives the step parse with eio, and a file that passes the buffer
//   of its reader gives the step capacity with eoverflow.
//
// Parses
//   Each parse is a pure function of a text, so a test feeds it crafted
//   text: kernel_clock_of_name, timekeeping_of_texts, idle_driver_of_name,
//   idle_governor_of_name, cpu_times_of_line, cpu_steal_of_line,
//   interrupt_columns_of_line, timer_counts_of_line, schedstat_of_text and
//   threads_of_stat.
//   cpu_times_of_line is the one parse of a line of /proc/stat: the steal of
//   each CPU here and the steal share of the start-up hook of
//   fixy/os/SpinBudget.h read their counts through it.
//
// Rate
//   The ticks of procfs count at the rate of AT_CLKTCK of the auxiliary
//   vector (foundation/os/Auxiliary.h).  read_procfs_tick_rate gives it, and
//   nanoseconds_of gives the nanoseconds of a count of ticks, or none for a
//   product that passes 64 bits.
//
// The readers read only through the doors of the base: the file door, the
// lines of a file of fixy/os/FileLines.h and the listing of
// foundation/os/Directory.h, so they issue no call of the kernel of their
// own.  The bodies are in src/fixy/os/HostReads.cpp.

#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/FlagBits.h>
#include <foundation/core/Index.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/WaitBudget.h>

#include <cstddef>
#include <cstdint>

namespace fixy::process {

// The id of a thread (fixy/os/Process.h).  The opaque declaration names its
// base type, so this header reads no other part of the process door.
enum class ThreadId : std::uint32_t;

}  // namespace fixy::process

namespace fixy::os {

using ::foundation::algebra::lattices::CpuIndex;

// The step of a read of a host fact that failed (the unknowns).
enum class HostReadStep : std::uint8_t {
    open,
    read,
    parse,
    capacity,
};

// The error of a read of a host fact: the step and its Errno.  The byte
// between them is a named member, so a copy of the error reads no byte that
// no store wrote.
struct HostReadError final {
    HostReadStep step = HostReadStep::open;
    std::uint8_t reserved = 0;
    ::foundation::os::Errno error = ::foundation::os::Errno::eio;

    [[nodiscard]] friend constexpr bool operator==(HostReadError, HostReadError) noexcept = default;
};

// A clocksource of the kernel, by its name in sysfs.  Each value is one bit,
// so a set of clocksources is a Bits of this enum.
enum class KernelClock : std::uint16_t {
    tsc = std::uint16_t{1} << 0U,
    tsc_early = std::uint16_t{1} << 1U,
    kvm_clock = std::uint16_t{1} << 2U,
    hpet = std::uint16_t{1} << 3U,
    acpi_pm = std::uint16_t{1} << 4U,
    arch_sys_counter = std::uint16_t{1} << 5U,
    hyperv_clocksource_tsc_page = std::uint16_t{1} << 6U,
    hyperv_clocksource_msr = std::uint16_t{1} << 7U,
    xen = std::uint16_t{1} << 8U,
    jiffies = std::uint16_t{1} << 9U,
    refined_jiffies = std::uint16_t{1} << 10U,
};

// The domain of the count of the names that no KernelClock names.
struct UnknownClock final {};

// The clocksource of the kernel and the clocksources that it offers.
struct TimekeepingFacts {
    ::foundation::core::Option<KernelClock> current{};
    ::foundation::core::Bits<KernelClock> available{};
    ::foundation::core::CountOf<UnknownClock, std::uint32_t> unknown_available{0U};
};

// The clocksource that name names, such as "kvm-clock", or none.
[[nodiscard]] ::foundation::core::Option<KernelClock> kernel_clock_of_name(::foundation::core::TextView name) noexcept;

// The facts of the texts of current_clocksource and of
// available_clocksource, each with or with no newline at its end.
[[nodiscard]] TimekeepingFacts timekeeping_of_texts(::foundation::core::TextView current,
                                                    ::foundation::core::TextView available) noexcept;

// The facts of clocksource0 of sysfs (the unknowns).
[[nodiscard]] ::foundation::core::Result<TimekeepingFacts, HostReadError>
read_timekeeping_facts(::foundation::core::IO io, ::foundation::core::Block block) noexcept;

// The cpuidle driver of the kernel.  absent is the text "none": the kernel
// has the cpuidle framework, and no driver holds it.
enum class IdleDriver : std::uint8_t {
    absent,
    intel_idle,
    acpi_idle,
    haltpoll,
    psci_idle,
};

// The cpuidle governor of the kernel.
enum class IdleGovernor : std::uint8_t {
    menu,
    teo,
    ladder,
    haltpoll,
};

// The driver and the governor, each none for a name that no enumerator
// names or for a file that the kernel does not give.
struct IdleFacts {
    ::foundation::core::Option<IdleDriver> driver{};
    ::foundation::core::Option<IdleGovernor> governor{};
};

// The driver that name names, such as "none" or "intel_idle", or none.
[[nodiscard]] ::foundation::core::Option<IdleDriver> idle_driver_of_name(::foundation::core::TextView name) noexcept;

// The governor that name names, such as "menu", or none.
[[nodiscard]] ::foundation::core::Option<IdleGovernor>
idle_governor_of_name(::foundation::core::TextView name) noexcept;

// The facts of /sys/devices/system/cpu/cpuidle (the unknowns).
[[nodiscard]] ::foundation::core::Result<IdleFacts, HostReadError>
read_idle_facts(::foundation::core::IO io, ::foundation::core::Block block) noexcept;

// The most idle states of one CPU, CPUIDLE_STATE_MAX of Linux, and the
// longest name of a state with its zero, CPUIDLE_NAME_LEN.
inline constexpr std::size_t kMaxIdleStates = 10;
inline constexpr std::size_t kIdleStateNameBytes = 16;

// A span of time in microseconds, as cpuidle gives it.
using IdleMicros = ::foundation::core::Quantity<::foundation::core::unit::Microsecond, std::uint32_t>;

// One idle state of a CPU: its name, the latency of its exit, the residency
// that pays for its entry, and whether the switch disable of sysfs turns it
// off.
struct IdleState {
    ::foundation::core::FixedText<kIdleStateNameBytes> name{};
    IdleMicros exit_latency{0U};
    IdleMicros target_residency{0U};
    bool is_disabled = false;
};

// The idle states of a CPU in the order of their numbers, state0 first.
using IdleStates = ::foundation::core::FixedList<IdleState, kMaxIdleStates>;

// The idle states of cpu (the unknowns).  A CPU with no cpuidle directory
// gives no state.  Complexity: one listing of a directory and four reads of
// a small file for each state.
[[nodiscard]] ::foundation::core::Result<IdleStates, HostReadError> read_idle_states(::foundation::core::Alloc alloc,
                                                                                     ::foundation::core::IO io,
                                                                                     ::foundation::core::Block block,
                                                                                     CpuIndex cpu) noexcept;

// The domain of a count of the ticks of the clock that procfs counts in.
struct ProcfsTick final {};
using ProcfsTicks = ::foundation::core::CountOf<ProcfsTick, std::uint64_t>;

// A span of time in nanoseconds.
using SpanNanoseconds = ::foundation::core::Quantity<::foundation::core::unit::Nanosecond, std::uint64_t>;

// The ticks of procfs in one second.
struct ProcfsTickRate {
    ProcfsTicks per_second{0U};
};

// The rate of AT_CLKTCK, or none when the auxiliary vector gives none.
[[nodiscard]] ::foundation::core::Option<ProcfsTickRate> read_procfs_tick_rate() noexcept;

// The nanoseconds of ticks at rate, or none for a rate of zero or a result
// that passes 64 bits.  The product of the ticks and 10^9 has 128 bits, so no
// step of the division wraps.
[[nodiscard]] ::foundation::core::Option<SpanNanoseconds> nanoseconds_of(ProcfsTicks ticks,
                                                                         ProcfsTickRate rate) noexcept;

// The counts of a line of the times of the CPUs of /proc/stat that a reader
// reads: user, nice, system, idle, iowait, irq, softirq and steal.
inline constexpr std::size_t kCpuTimeCounts = 8;

// The column of each count of a line of the times of the CPUs, in the order
// of /proc/stat.
namespace cpu_time_column {
inline constexpr ::foundation::core::Index<kCpuTimeCounts> user{::foundation::core::index<0>()};
inline constexpr ::foundation::core::Index<kCpuTimeCounts> nice{::foundation::core::index<1>()};
inline constexpr ::foundation::core::Index<kCpuTimeCounts> system{::foundation::core::index<2>()};
inline constexpr ::foundation::core::Index<kCpuTimeCounts> idle{::foundation::core::index<3>()};
inline constexpr ::foundation::core::Index<kCpuTimeCounts> iowait{::foundation::core::index<4>()};
inline constexpr ::foundation::core::Index<kCpuTimeCounts> irq{::foundation::core::index<5>()};
inline constexpr ::foundation::core::Index<kCpuTimeCounts> softirq{::foundation::core::index<6>()};
// The ticks in which the hypervisor ran another task while the vCPU could
// run.
inline constexpr ::foundation::core::Index<kCpuTimeCounts> steal{::foundation::core::index<7>()};
}  // namespace cpu_time_column

// Whose times a line of /proc/stat holds.
enum class CpuTimesOwner : std::uint8_t {
    // The line "cpu" of each CPU together.
    all_cpus,
    // The line "cpuN" of the CPU N.
    one_cpu,
};

// The times of one line of /proc/stat: whose times it holds, the CPU of a
// line of one CPU (zero for the line of each CPU together), and its first
// kCpuTimeCounts counts (the columns).  The array holds the raw ticks,
// because a FixedArray builds each element empty, and count_at gives each
// one as ProcfsTicks.
struct CpuTimes {
    CpuTimesOwner owner = CpuTimesOwner::all_cpus;
    CpuIndex cpu{std::uint32_t{0}};
    ::foundation::core::FixedArray<std::uint64_t, kCpuTimeCounts> ticks{};

    // The count of a column, such as cpu_time_column::steal.
    [[nodiscard]] constexpr ProcfsTicks count_at(::foundation::core::Index<kCpuTimeCounts> column) const noexcept {
        return ProcfsTicks{ticks.at(column)};
    }
};

// The times of a line "cpu ..." or "cpuN ..." of /proc/stat, or none for each
// other line.  The parse is a pure function of the text, with no IO and no
// tag, so each reader of the file keeps its own read.  A line with fewer than
// kCpuTimeCounts counts, a word that is no number, and a CPU number at or
// past cpu_capacity give none.  The line can hold more counts after them.
// Complexity: linear in the line.
[[nodiscard]] ::foundation::core::Option<CpuTimes> cpu_times_of_line(::foundation::core::TextView line) noexcept;

// The steal share of the times of a line: the steal over the sum of the
// kCpuTimeCounts counts, in thousandths, or none for a sum of zero or a sum
// that passes 64 bits.
[[nodiscard]] ::foundation::core::Option<::foundation::os::StealShare> steal_share_of(CpuTimes const& times) noexcept;

// The steal of one CPU: the ticks in which the hypervisor ran another task
// while this vCPU could run.
struct CpuSteal {
    CpuIndex cpu{std::uint32_t{0}};
    ProcfsTicks steal{0U};
};

// The steal of a line "cpuN user nice system idle iowait irq softirq steal
// ..." of /proc/stat, or none for each other line, such as the line "cpu" of
// each CPU together (cpu_times_of_line).
[[nodiscard]] ::foundation::core::Option<CpuSteal> cpu_steal_of_line(::foundation::core::TextView line) noexcept;

// The steal of each CPU of /proc/stat in the order of the file (the header).
// Complexity: one read of the lines of the file, and one allocation of the
// result.
[[nodiscard]] ::foundation::core::Result<::foundation::core::HeapArray<CpuSteal>, HostReadError>
read_cpu_steal(::foundation::core::Alloc alloc, ::foundation::core::IO io, ::foundation::core::Block block,
               ::foundation::core::Nondet nondet) noexcept;

// The line of /proc/interrupts that counts the interrupts of the local timer
// of each CPU: LOC on x86_64, and arch_timer on aarch64.
enum class TimerLine : std::uint8_t {
    local_timer,
    arch_timer,
};

// The domain of a count of the interrupts of a local timer.
struct TimerInterrupt final {};
using TimerCount = ::foundation::core::CountOf<TimerInterrupt, std::uint64_t>;

// The count of the local timer of one CPU.
struct CpuTimerCount {
    CpuIndex cpu{std::uint32_t{0}};
    TimerCount count{0U};
};

// The counts of the local timer of each CPU, and the line that gave them.
struct LocalTimerCounts {
    TimerLine line = TimerLine::local_timer;
    ::foundation::core::HeapArray<CpuTimerCount, ::foundation::core::WithHolder> counts{};
};

// The CPU of each column of the header line "CPU0 CPU1 ..." of
// /proc/interrupts, in the order of the columns.  An offline CPU has no
// column.  none for a line with no column, for a word that names no CPU, and
// for a CPU at or past cpu_capacity.  Complexity: two walks of the words of
// the line, and one allocation.
[[nodiscard]] ::foundation::core::Option<::foundation::core::HeapArray<CpuIndex>>
interrupt_columns_of_line(::foundation::core::Alloc alloc, ::foundation::core::TextView line) noexcept;

// The check of a timer line of /proc/interrupts that failed.
enum class TimerLineBreak : std::uint8_t {
    // The line holds fewer counts than the header holds columns.
    short_row,
    // A count is no number.
    bad_count,
};

// The counts of line for the CPUs of columns, when line is the timer line
// wanted: the label "LOC:" for local_timer, or a label that ends with ":"
// and the last word "arch_timer" for arch_timer.  none for each other line.
// A timer line that fails a check gives its TimerLineBreak, never a guess.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Option<::foundation::core::HeapArray<CpuTimerCount>>,
                                         TimerLineBreak>
timer_counts_of_line(::foundation::core::Alloc alloc, ::foundation::core::TextView line,
                     ::foundation::core::View<CpuIndex const> columns, TimerLine wanted) noexcept;

// The counts of the local timer of each online CPU (the header), or none
// when the file holds no timer line of this architecture.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Option<LocalTimerCounts>, HostReadError>
read_local_timer_counts(::foundation::core::Alloc alloc, ::foundation::core::IO io, ::foundation::core::Block block,
                        ::foundation::core::Nondet nondet) noexcept;

// The domain of a count of the runs of a thread on a CPU.
struct Timeslice final {};

// The schedstat of a thread: the time it ran on a CPU, the time it waited
// on a run queue, and the count of its runs.
struct ThreadSchedStat {
    SpanNanoseconds run_time{0U};
    SpanNanoseconds run_delay{0U};
    ::foundation::core::CountOf<Timeslice, std::uint64_t> timeslices{0U};
};

// The schedstat of the text "run delay timeslices" of a schedstat file, or
// none when the text holds fewer than three numbers.
[[nodiscard]] ::foundation::core::Option<ThreadSchedStat> schedstat_of_text(::foundation::core::TextView text) noexcept;

// The threads of a process, as the stat line of its first thread gives them.
struct ProcessThreads {
    // The threads that the kernel did not free.  A first thread that ended counts until the
    // end of the process.
    std::uint64_t count = 0;
    bool has_first_ended = false;
};

// The threads of the text of /proc/self/stat, or none when the text is no such line.  The
// name of the process can hold blanks and parentheses, so the fields start after the last ")".
[[nodiscard]] ::foundation::core::Option<ProcessThreads> threads_of_stat(::foundation::core::TextView text) noexcept;

[[nodiscard]] ::foundation::core::Result<ProcessThreads, HostReadError>
read_process_threads(::foundation::core::IO io, ::foundation::core::Block block,
                     ::foundation::core::Nondet nondet) noexcept;

// The CPUs that share the L3 cache of cpu, or none on a host that gives no such list.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Option<::foundation::algebra::lattices::AffinityMask>,
                                         HostReadError>
read_l3_group(::foundation::core::IO io, ::foundation::core::Block block,
              ::foundation::algebra::lattices::CpuIndex cpu) noexcept;

// The schedstat of the calling thread, or none on a kernel with no
// CONFIG_SCHED_INFO, which gives no file (the unknowns).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Option<ThreadSchedStat>, HostReadError>
read_thread_schedstat(::foundation::core::IO io, ::foundation::core::Block block,
                      ::foundation::core::Nondet nondet) noexcept;

// The schedstat of thread of this process, or none on such a kernel or for
// a thread that ended.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Option<ThreadSchedStat>, HostReadError>
read_task_schedstat(::foundation::core::IO io, ::foundation::core::Block block, ::foundation::core::Nondet nondet,
                    ::fixy::process::ThreadId thread) noexcept;

}  // namespace fixy::os
